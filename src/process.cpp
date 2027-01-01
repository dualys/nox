#include "nox/process.hpp"

#include <cerrno>
#include <cstring>
#include <string>
#include <vector>

#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace nox {
namespace {
void check_spawn_error(int error, const char* operation) {
    if (error != 0) throw ProcessError(std::string(operation) + ": " + std::strerror(error));
}
}

ProcessResult Process::run(const ProcessSpec& spec) {
    if (spec.executable.empty()) throw ProcessError("executable must not be empty");

    std::vector<std::string> storage;
    storage.reserve(spec.arguments.size() + 1);
    storage.push_back(spec.executable);
    for (const auto& arg : spec.arguments) storage.push_back(arg);

    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& arg : storage) argv.push_back(arg.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    check_spawn_error(error, "posix_spawn_file_actions_init");
    bool initialized = true;
    auto destroy_actions = [&]() noexcept {
        if (initialized) {
            (void)posix_spawn_file_actions_destroy(&actions);
            initialized = false;
        }
    };

    if (spec.working_directory.has_value()) {
#if defined(__GLIBC__) || defined(__FreeBSD__)
        error = posix_spawn_file_actions_addchdir_np(&actions, spec.working_directory->c_str());
        if (error != 0) {
            destroy_actions();
            check_spawn_error(error, "posix_spawn_file_actions_addchdir_np");
        }
#else
        destroy_actions();
        throw ProcessError("working-directory execution is not supported by this platform backend");
#endif
    }

    pid_t pid = -1;
    const auto started = std::chrono::steady_clock::now();
    error = posix_spawnp(&pid, spec.executable.c_str(), &actions, nullptr, argv.data(), environ);
    destroy_actions();
    check_spawn_error(error, "posix_spawnp");

    int status = 0;
    for (;;) {
        const pid_t waited = waitpid(pid, &status, 0);
        if (waited == pid) break;
        if (waited == -1 && errno == EINTR) continue;
        if (waited == -1) throw ProcessError(std::string("waitpid: ") + std::strerror(errno));
    }

    ProcessResult result;
    result.process_id = static_cast<int>(pid);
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
