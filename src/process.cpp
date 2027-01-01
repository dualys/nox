#include "nox/process.hpp"
#include "process_test_hooks.hpp"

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

#if defined(NOX_ENABLE_PROCESS_TEST_HOOKS)
namespace detail {
namespace {
struct FailureState {
    ProcessFailurePoint point{};
    std::size_t remaining_calls{0};
    int error_code{0};
};

FailureState failure_state;
}

void fail_on_call(ProcessFailurePoint point, std::size_t call_number, int error_code) {
    failure_state = {point, call_number, error_code};
}

void clear_failure() {
    failure_state = {};
}

int failure_for(ProcessFailurePoint point) noexcept {
    if (failure_state.remaining_calls == 0 || failure_state.point != point) return 0;
    if (--failure_state.remaining_calls != 0) return 0;
    const int error_code = failure_state.error_code;
    failure_state = {};
    return error_code;
}
}
#endif

namespace {
int injected_error(detail::ProcessFailurePoint point) noexcept {
#if defined(NOX_ENABLE_PROCESS_TEST_HOOKS)
    return detail::failure_for(point);
#else
    (void)point;
    return 0;
#endif
}

[[noreturn]] void throw_error(int error, const char* operation, const char* stage = nullptr) {
    throw ProcessError(std::string(operation) + ": " + std::strerror(error),
                       stage == nullptr ? operation : stage, error);
}

void check_error(int error, const char* operation) {
    if (error != 0) throw_error(error, operation);
}

void close_fd(int& fd) noexcept {
    if (fd >= 0) {
#if defined(__linux__)
        // Linux releases the descriptor even when close reports EINTR.
        (void)::close(fd);
#else
        while (::close(fd) == -1 && errno == EINTR) {}
#endif
        fd = -1;
    }
}

void close_pipe(int pipe_fds[2]) noexcept {
    close_fd(pipe_fds[0]);
    close_fd(pipe_fds[1]);
}

void create_pipe(int pipe_fds[2], const char* stage) {
    const int injected = injected_error(detail::ProcessFailurePoint::pipe);
    if (injected != 0) {
        errno = injected;
        throw_error(errno, stage);
    }
#if defined(__linux__)
    if (::pipe2(pipe_fds, O_CLOEXEC) == -1) throw_error(errno, stage);
#else
    if (::pipe(pipe_fds) == -1) throw_error(errno, stage);
    for (int fd : {pipe_fds[0], pipe_fds[1]}) {
        if (::fcntl(fd, F_SETFD, FD_CLOEXEC) == -1) {
            const int saved = errno;
            close_pipe(pipe_fds);
            throw_error(saved, "fcntl pipe descriptor");
        }
    }
#endif

    for (int index = 0; index < 2; ++index) {
        if (pipe_fds[index] >= STDERR_FILENO + 1) continue;
        const int moved = ::fcntl(pipe_fds[index], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        if (moved == -1) {
            const int saved = errno;
            close_pipe(pipe_fds);
            throw_error(saved, "fcntl pipe descriptor");
        }
        close_fd(pipe_fds[index]);
        pipe_fds[index] = moved;
    }
}

void append_from_fd(int& fd, std::string& destination, std::uint64_t& total_bytes,
                    bool& truncated, std::size_t capture_limit) {
    char buffer[8192];
    const int injected = injected_error(detail::ProcessFailurePoint::read);
    const ssize_t count = injected != 0 ? (errno = injected, -1) : ::read(fd, buffer, sizeof(buffer));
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
        throw_error(errno, "read");
    }
}
}

ProcessResult Process::run(const ProcessSpec& spec) {
    if (spec.executable.empty()) throw ProcessError("executable must not be empty", "validate");

    std::vector<std::string> storage;
    storage.reserve(spec.arguments.size() + 1);
    storage.push_back(spec.executable);
    for (const auto& arg : spec.arguments) storage.push_back(arg);
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& arg : storage) argv.push_back(arg.data());
    argv.push_back(nullptr);

    int out_pipe[2]{-1, -1};
    int err_pipe[2]{-1, -1};
    create_pipe(out_pipe, "pipe stdout");
    try {
        create_pipe(err_pipe, "pipe stderr");
    } catch (...) {
        close_pipe(out_pipe);
        throw;
    }

    auto cleanup_pipes = [&]() noexcept {
        close_pipe(out_pipe);
        close_pipe(err_pipe);
    };

    posix_spawn_file_actions_t actions;
    int error = injected_error(detail::ProcessFailurePoint::file_actions_init);
    if (error == 0) error = posix_spawn_file_actions_init(&actions);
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

    const char* action_operation = "posix_spawn_file_actions_adddup2";
    error = injected_error(detail::ProcessFailurePoint::file_actions_adddup2);
    if (error == 0) error = posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    if (error == 0) error = posix_spawn_file_actions_adddup2(&actions, err_pipe[1], STDERR_FILENO);
    if (error == 0) {
        action_operation = "posix_spawn_file_actions_addclose";
        error = posix_spawn_file_actions_addclose(&actions, out_pipe[0]);
    }
    if (error == 0) error = posix_spawn_file_actions_addclose(&actions, err_pipe[0]);
    if (error == 0) error = posix_spawn_file_actions_addclose(&actions, out_pipe[1]);
    if (error == 0) error = posix_spawn_file_actions_addclose(&actions, err_pipe[1]);

    if (error == 0 && spec.working_directory.has_value()) {
#if defined(__GLIBC__) || defined(__FreeBSD__)
        action_operation = "posix_spawn_file_actions_addchdir_np";
        error = posix_spawn_file_actions_addchdir_np(&actions, spec.working_directory->c_str());
#else
        destroy_actions();
        cleanup_pipes();
        throw ProcessError("working-directory execution is not supported by this platform backend",
                           "working_directory", ENOTSUP);
#endif
    }
    if (error != 0) {
        destroy_actions();
        cleanup_pipes();
        check_error(error, action_operation);
    }

    pid_t pid = -1;
    const auto started = std::chrono::steady_clock::now();
    error = injected_error(detail::ProcessFailurePoint::spawn);
    if (error == 0)
        error = posix_spawnp(&pid, spec.executable.c_str(), &actions, nullptr, argv.data(), environ);
    destroy_actions();
    close_fd(out_pipe[1]);
    close_fd(err_pipe[1]);
    if (error != 0) {
        cleanup_pipes();
        throw_error(error, "posix_spawnp", "spawn");
    }

    for (int fd : {out_pipe[0], err_pipe[0]}) {
        const int injected = injected_error(detail::ProcessFailurePoint::fcntl);
        const int flags = injected != 0 ? (errno = injected, -1) : ::fcntl(fd, F_GETFL, 0);
        const int set_result = flags == -1 ? -1 : ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        if (flags == -1 || set_result == -1) {
            const int saved = errno;
            (void)::kill(pid, SIGKILL);
            int ignored = 0;
            while (::waitpid(pid, &ignored, 0) == -1 && errno == EINTR) {}
            cleanup_pipes();
            throw_error(saved, "fcntl", "configure_descriptors");
        }
    }

    ProcessResult result;
    result.process_id = static_cast<int>(pid);
    int status = 0;
    bool child_owned = true;
    bool child_exited = false;
    std::chrono::steady_clock::time_point drain_deadline;
    constexpr auto poll_interval = std::chrono::milliseconds(50);
    constexpr auto drain_grace = std::chrono::milliseconds(200);
    try {
        while (!child_exited || out_pipe[0] >= 0 || err_pipe[0] >= 0) {
            if (!child_exited) {
                const int injected = injected_error(detail::ProcessFailurePoint::waitpid);
                const int options = out_pipe[0] >= 0 || err_pipe[0] >= 0 ? WNOHANG : 0;
                const pid_t waited = injected != 0
                    ? (errno = injected, -1) : ::waitpid(pid, &status, options);
                if (waited == pid) {
                    child_exited = true;
                    child_owned = false;
                    drain_deadline = std::chrono::steady_clock::now() + drain_grace;
                } else if (waited == -1 && errno != EINTR) {
                    if (errno == ECHILD) child_owned = false;
                    throw_error(errno, "waitpid");
                }
            }
            if (out_pipe[0] < 0 && err_pipe[0] < 0) continue;
            if (child_exited && std::chrono::steady_clock::now() >= drain_deadline) {
                result.standard_output_incomplete = out_pipe[0] >= 0;
                result.standard_error_incomplete = err_pipe[0] >= 0;
                cleanup_pipes();
                break;
            }

            pollfd descriptors[2]{
                {out_pipe[0], static_cast<short>(POLLIN | POLLHUP), 0},
                {err_pipe[0], static_cast<short>(POLLIN | POLLHUP), 0}
            };
            const int injected = injected_error(detail::ProcessFailurePoint::poll);
            const int ready = injected != 0 ? (errno = injected, -1)
                                            : ::poll(descriptors, 2, static_cast<int>(poll_interval.count()));
            if (ready == -1) {
                if (errno == EINTR) continue;
                throw_error(errno, "poll");
            }
            if ((descriptors[0].revents & POLLNVAL) || (descriptors[1].revents & POLLNVAL))
                throw_error(EBADF, "poll");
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
        cleanup_pipes();
        if (child_owned) {
            (void)::kill(pid, SIGKILL);
            int ignored = 0;
            while (::waitpid(pid, &ignored, 0) == -1 && errno == EINTR) {}
        }
        throw;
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
