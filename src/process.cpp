#include "nox/process.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <poll.h>
#include <signal.h>
#include <string>
#include <vector>

#include <fcntl.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace nox {
namespace {
void check_error(int error, const char* operation) {
    if (error != 0) throw ProcessError(std::string(operation) + ": " + std::strerror(error));
}

void close_fd(int& fd) noexcept {
    if (fd >= 0) {
        while (::close(fd) == -1 && errno == EINTR) {}
        fd = -1;
    }
}

void append_from_fd(int& fd, std::string& destination, std::uint64_t& total_bytes,
                    bool& truncated, std::size_t capture_limit) {
    char buffer[8192];
    const ssize_t count = ::read(fd, buffer, sizeof(buffer));
    if (count > 0) {
        const auto amount = static_cast<std::size_t>(count);
        if (total_bytes <= std::numeric_limits<std::uint64_t>::max() - amount)
            total_bytes += amount;
        else
            total_bytes = std::numeric_limits<std::uint64_t>::max();

        const std::size_t remaining = destination.size() < capture_limit
            ? capture_limit - destination.size() : 0;
        const std::size_t stored = std::min(amount, remaining);
        destination.append(buffer, stored);
        if (stored < amount) truncated = true;
    } else if (count == 0) {
        close_fd(fd);
    } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
        throw ProcessError(std::string("read: ") + std::strerror(errno));
    }
}
}

ProcessResult Process::run(const ProcessSpec& spec) {
    if (spec.executable.empty()) throw ProcessError("executable must not be empty");

    int out_pipe[2]{-1, -1};
    int err_pipe[2]{-1, -1};
    if (::pipe(out_pipe) == -1) throw ProcessError(std::string("pipe stdout: ") + std::strerror(errno));
    if (::pipe(err_pipe) == -1) {
        const int saved = errno;
        close_fd(out_pipe[0]); close_fd(out_pipe[1]);
        throw ProcessError(std::string("pipe stderr: ") + std::strerror(saved));
    }

    auto cleanup_pipes = [&]() noexcept {
        close_fd(out_pipe[0]); close_fd(out_pipe[1]);
        close_fd(err_pipe[0]); close_fd(err_pipe[1]);
    };

    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error != 0) {
        cleanup_pipes();
        check_error(error, "posix_spawn_file_actions_init");
    }
    bool actions_initialized = true;
    auto destroy_actions = [&]() noexcept {
        if (actions_initialized) {
            (void)posix_spawn_file_actions_destroy(&actions);
            actions_initialized = false;
        }
    };

    error = posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    if (error == 0) error = posix_spawn_file_actions_adddup2(&actions, err_pipe[1], STDERR_FILENO);
    if (error == 0) error = posix_spawn_file_actions_addclose(&actions, out_pipe[0]);
    if (error == 0) error = posix_spawn_file_actions_addclose(&actions, err_pipe[0]);
    if (error == 0) error = posix_spawn_file_actions_addclose(&actions, out_pipe[1]);
    if (error == 0) error = posix_spawn_file_actions_addclose(&actions, err_pipe[1]);

    if (error == 0 && spec.working_directory.has_value()) {
#if defined(__GLIBC__) || defined(__FreeBSD__)
        error = posix_spawn_file_actions_addchdir_np(&actions, spec.working_directory->c_str());
#else
        destroy_actions();
        cleanup_pipes();
        throw ProcessError("working-directory execution is not supported by this platform backend");
#endif
    }
    if (error != 0) {
        destroy_actions();
        cleanup_pipes();
        check_error(error, "posix_spawn_file_actions");
    }

    std::vector<std::string> storage;
    storage.reserve(spec.arguments.size() + 1);
    storage.push_back(spec.executable);
    for (const auto& arg : spec.arguments) storage.push_back(arg);
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& arg : storage) argv.push_back(arg.data());
    argv.push_back(nullptr);

    pid_t pid = -1;
    const auto started = std::chrono::steady_clock::now();
    error = posix_spawnp(&pid, spec.executable.c_str(), &actions, nullptr, argv.data(), environ);
    destroy_actions();
    close_fd(out_pipe[1]);
    close_fd(err_pipe[1]);
    if (error != 0) {
        cleanup_pipes();
        throw ProcessError(std::string("posix_spawnp: ") + std::strerror(error), "spawn", error);
    }

    for (int fd : {out_pipe[0], err_pipe[0]}) {
        const int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags == -1 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
            const int saved = errno;
            (void)::kill(pid, SIGKILL);
            int ignored = 0;
            while (::waitpid(pid, &ignored, 0) == -1 && errno == EINTR) {}
            cleanup_pipes();
            throw ProcessError(std::string("fcntl: ") + std::strerror(saved));
        }
    }

    ProcessResult result;
    result.process_id = static_cast<int>(pid);
    try {
        while (out_pipe[0] >= 0 || err_pipe[0] >= 0) {
            pollfd descriptors[2]{
                {out_pipe[0], static_cast<short>(POLLIN | POLLHUP), 0},
                {err_pipe[0], static_cast<short>(POLLIN | POLLHUP), 0}
            };
            const int ready = ::poll(descriptors, 2, -1);
            if (ready == -1) {
                if (errno == EINTR) continue;
                throw ProcessError(std::string("poll: ") + std::strerror(errno));
            }
            if (out_pipe[0] >= 0 && descriptors[0].revents != 0)
                append_from_fd(out_pipe[0], result.standard_output,
                               result.standard_output_bytes, result.standard_output_truncated,
                               spec.max_capture_bytes_per_stream);
            if (err_pipe[0] >= 0 && descriptors[1].revents != 0)
                append_from_fd(err_pipe[0], result.standard_error,
                               result.standard_error_bytes, result.standard_error_truncated,
                               spec.max_capture_bytes_per_stream);
        }
    } catch (...) {
        (void)::kill(pid, SIGKILL);
        int ignored = 0;
        while (::waitpid(pid, &ignored, 0) == -1 && errno == EINTR) {}
        cleanup_pipes();
        throw;
    }

    int status = 0;
    for (;;) {
        const pid_t waited = ::waitpid(pid, &status, 0);
        if (waited == pid) break;
        if (waited == -1 && errno == EINTR) continue;
        if (waited == -1) throw ProcessError(std::string("waitpid: ") + std::strerror(errno));
    }

    result.elapsed = std::chrono::steady_clock::now() - started;
    if (WIFEXITED(status)) {
        result.termination = ProcessTermination::exited;
        result.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.termination = ProcessTermination::signaled;
        result.signal_number = WTERMSIG(status);
    } else {
        throw ProcessError("process ended in an unexpected wait state");
    }
    return result;
}

} // namespace nox
