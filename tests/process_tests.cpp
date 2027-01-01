#include "nox/process.hpp"
#include "../src/process_test_hooks.hpp"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <functional>
#include <iostream>
#include <initializer_list>
#include <string>
#include <stdexcept>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#if defined(__linux__)
#include <sys/prctl.h>
#endif

namespace {
const std::string helper_path = NOX_TEST_HELPER_PATH;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

nox::ProcessSpec helper(std::initializer_list<std::string> arguments = {}) {
    nox::ProcessSpec spec;
    spec.executable = helper_path;
    spec.arguments = arguments;
    return spec;
}

void run_case(const char* name, const std::function<void()>& test) {
    try {
        std::cout << "[RUN] " << name << std::endl;
        test();
        std::cout << "[PASS] " << name << '\n';
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(name) + ": " + error.what());
    }
}

std::size_t open_descriptor_count() {
    const long limit = ::sysconf(_SC_OPEN_MAX);
    const long max_fd = limit > 0 && limit < 4096 ? limit : 4096;
    std::size_t count = 0;
    for (int fd = 0; fd < max_fd; ++fd) {
        if (::fcntl(fd, F_GETFD) != -1) ++count;
    }
    return count;
}

class PathOverride {
public:
    explicit PathOverride(const std::string& path) {
        const char* current = std::getenv("PATH");
        had_original_ = current != nullptr;
        if (had_original_) original_ = current;
        if (::setenv("PATH", path.c_str(), 1) != 0)
            throw std::runtime_error("could not set PATH for lookup test");
    }

    ~PathOverride() {
        if (had_original_) (void)::setenv("PATH", original_.c_str(), 1);
        else (void)::unsetenv("PATH");
    }

private:
    bool had_original_{false};
    std::string original_;
};

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        std::string pattern = (std::filesystem::temp_directory_path() /
                               "nox-process-tests-XXXXXX").string();
        char* path = ::mkdtemp(pattern.data());
        if (path == nullptr) throw std::runtime_error("mkdtemp failed");
        path_ = std::filesystem::canonical(path);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        (void)std::filesystem::remove_all(path_, error);
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

void test_execution_and_exit_status() {
    const auto success = nox::Process::run(helper({"exit", "0"}));
    require(success.termination == nox::ProcessTermination::exited, "exit 0 should be normal");
    require(success.exit_code == 0, "exit 0 should preserve status");
    require(success.process_id > 0, "PID should be positive");

    const auto failure = nox::Process::run(helper({"exit", "23"}));
    require(failure.termination == nox::ProcessTermination::exited, "nonzero exit should be normal");
    require(failure.exit_code == 23, "nonzero status should be preserved");

    const auto exit_127 = nox::Process::run(helper({"exit", "127"}));
    require(exit_127.termination == nox::ProcessTermination::exited && exit_127.exit_code == 127,
            "exit 127 should be preserved as a normal exit");

    const auto signaled = nox::Process::run(helper({"signal", std::to_string(SIGTERM)}));
    require(signaled.termination == nox::ProcessTermination::signaled, "signal termination should be reported");
    require(signaled.signal_number == SIGTERM, "terminating signal should be preserved");
}

void test_executable_errors_and_path_lookup() {
    nox::ProcessSpec empty;
    bool empty_rejected = false;
    try {
        (void)nox::Process::run(empty);
    } catch (const nox::ProcessError& error) {
        empty_rejected = true;
        require(error.stage() == "validate", "empty executable should identify validation stage");
    }
    require(empty_rejected, "empty executable should be rejected");

    nox::ProcessSpec missing;
    missing.executable = (std::filesystem::temp_directory_path() /
        ("nox-missing-executable-" + std::to_string(::getpid()))).string();
#if defined(__OpenBSD__)
    const auto missing_result = nox::Process::run(missing);
    require(missing_result.termination == nox::ProcessTermination::exited &&
            missing_result.exit_code == 127, "missing executable should exit 127 on OpenBSD");
#else
    bool missing_rejected = false;
    try {
        (void)nox::Process::run(missing);
    } catch (const nox::ProcessError& error) {
        missing_rejected = true;
        require(error.stage() == "spawn", "missing executable should identify spawn stage");
        require(error.error_code() == ENOENT, "missing executable should preserve ENOENT");
    }
    require(missing_rejected, "missing executable should be rejected");
#endif

    nox::ProcessSpec invalid_path;
    invalid_path.executable = std::filesystem::path(helper_path).parent_path().string();
#if defined(__OpenBSD__)
    const auto invalid_result = nox::Process::run(invalid_path);
    require(invalid_result.termination == nox::ProcessTermination::exited &&
            invalid_result.exit_code == 127, "directory path should exit 127 on OpenBSD");
#else
    bool invalid_rejected = false;
    try {
        (void)nox::Process::run(invalid_path);
    } catch (const nox::ProcessError& error) {
        invalid_rejected = true;
        require(error.stage() == "spawn", "invalid executable path should identify spawn stage");
        require(error.error_code() != 0, "invalid executable path should preserve an error code");
    }
    require(invalid_rejected, "directory path should not be executable");
#endif

    PathOverride path(std::filesystem::path(helper_path).parent_path().string());
    nox::ProcessSpec from_path;
    from_path.executable = std::filesystem::path(helper_path).filename().string();
    from_path.arguments = {"stdout", "found-via-path"};
    const auto found = nox::Process::run(from_path);
    require(found.exit_code == 0 && found.standard_output == "found-via-path",
            "executable should be found through PATH");
}

void test_arguments_are_passed_without_shell_interpretation() {
    const std::vector<std::string> arguments{"two words", "quotes'\"\\", "$literal;*[]", "utf8-\xE2\x9C\x93"};
    auto spec = helper({"args"});
    spec.arguments.insert(spec.arguments.end(), arguments.begin(), arguments.end());
    const auto result = nox::Process::run(spec);
    std::string expected;
    for (const auto& argument : arguments) expected += argument + '\n';
    require(result.standard_output == expected, "arguments with spaces and special characters should be exact");
}

void test_output_capture_and_byte_counts() {
    const auto empty = nox::Process::run(helper({"exit", "0"}));
    require(empty.standard_output.empty() && empty.standard_error.empty(), "silent child should have empty streams");
    require(empty.standard_output_bytes == 0 && empty.standard_error_bytes == 0,
            "silent child should report zero bytes");
    require(!empty.standard_output_incomplete && !empty.standard_error_incomplete,
            "normally closed streams should have complete captures");

    const auto stdout_only = nox::Process::run(helper({"stdout", "only-out"}));
    require(stdout_only.standard_output == "only-out", "stdout-only output should be captured");
    require(stdout_only.standard_error.empty(), "stdout-only child should have empty stderr");
    require(stdout_only.standard_output_bytes == 8, "stdout byte count should be exact");

    const auto stderr_only = nox::Process::run(helper({"stderr", "only-err"}));
    require(stderr_only.standard_error == "only-err", "stderr-only output should be captured");
    require(stderr_only.standard_output.empty(), "stderr-only child should have empty stdout");
    require(stderr_only.standard_error_bytes == 8, "stderr byte count should be exact");

    const auto both = nox::Process::run(helper({"both", "out", "err"}));
    require(both.standard_output == "out" && both.standard_error == "err",
            "stdout and stderr should be captured independently");
    require(both.standard_output_bytes == 3 && both.standard_error_bytes == 3,
            "both stream byte counts should be exact");
}

void test_capture_limits_keep_draining_both_streams() {
    auto stdout_spec = helper({"stdout", "abcdefghij"});
    stdout_spec.max_capture_bytes_per_stream = 4;
    const auto stdout_result = nox::Process::run(stdout_spec);
    require(stdout_result.standard_output == "abcd", "stdout should respect its capture limit");
    require(stdout_result.standard_output_bytes == 10 && stdout_result.standard_output_truncated,
            "stdout truncation should retain the full byte count");

    auto stderr_spec = helper({"stderr", "klmnopqrst"});
    stderr_spec.max_capture_bytes_per_stream = 4;
    const auto stderr_result = nox::Process::run(stderr_spec);
    require(stderr_result.standard_error == "klmn", "stderr should respect its capture limit");
    require(stderr_result.standard_error_bytes == 10 && stderr_result.standard_error_truncated,
            "stderr truncation should retain the full byte count");

    auto zero_limit = helper({"stdout", "discard-me"});
    zero_limit.max_capture_bytes_per_stream = 0;
    const auto zero_result = nox::Process::run(zero_limit);
    require(zero_result.standard_output.empty() && zero_result.standard_output_bytes == 10,
            "zero capture limit should still drain and count output");
    require(zero_result.standard_output_truncated, "zero capture limit should mark output truncated");

    constexpr std::size_t output_size = 1024U * 1024U;
    auto bulk = helper({"bulk", std::to_string(output_size)});
    bulk.max_capture_bytes_per_stream = 1024;
    const auto large = nox::Process::run(bulk);
    require(large.exit_code == 0, "large dual-stream child should finish without blocking");
    require(large.standard_output_bytes == output_size && large.standard_error_bytes == output_size,
            "large output byte counts should be exact on both streams");
    require(large.standard_output.size() == 1024 && large.standard_error.size() == 1024,
            "large output should retain only each stream's limit");
    require(large.standard_output.find_first_not_of('o') == std::string::npos &&
            large.standard_error.find_first_not_of('e') == std::string::npos,
            "large stream contents should remain independent");
    require(large.standard_output_truncated && large.standard_error_truncated,
            "both large streams should report truncation");
}

void test_working_directory_behavior() {
    TemporaryDirectory directory;
    auto valid = helper({"cwd"});
    valid.working_directory = directory.path().string();
#if defined(__GLIBC__) || defined(__FreeBSD__)
    const auto result = nox::Process::run(valid);
    require(result.standard_output == directory.path().string(), "valid working directory should be applied");
#else
    bool unsupported = false;
    try {
        (void)nox::Process::run(valid);
    } catch (const nox::ProcessError& error) {
        unsupported = true;
        require(error.stage() == "working_directory", "unsupported cwd should identify its stage");
        require(error.error_code() == ENOTSUP, "unsupported cwd should expose ENOTSUP");
    }
    require(unsupported, "platform without spawn chdir extension should report it explicitly");
#endif

#if defined(__GLIBC__) || defined(__FreeBSD__)
    auto missing = helper({"cwd"});
    missing.working_directory = (directory.path() / "does-not-exist").string();
    bool missing_rejected = false;
    try {
        (void)nox::Process::run(missing);
    } catch (const nox::ProcessError& error) {
        missing_rejected = true;
        require(error.stage() == "spawn", "missing working directory should fail during spawn");
        require(error.error_code() == ENOENT, "missing working directory should preserve ENOENT");
    }
    require(missing_rejected, "missing working directory should be rejected");

    if (::geteuid() == 0) {
        std::cout << "[SKIP] inaccessible working directory: effective UID 0 bypasses mode bits\n";
    } else {
        const auto restricted = directory.path() / "restricted";
        require(::mkdir(restricted.c_str(), S_IRWXU) == 0, "could not create restricted directory");
        require(::chmod(restricted.c_str(), 0) == 0, "could not remove directory permissions");
        auto inaccessible = helper({"cwd"});
        inaccessible.working_directory = restricted.string();
        bool rejected = false;
        try {
            (void)nox::Process::run(inaccessible);
        } catch (const nox::ProcessError& error) {
            rejected = true;
            require(error.stage() == "spawn", "inaccessible working directory should fail during spawn");
            require(error.error_code() == EACCES, "inaccessible working directory should preserve EACCES");
        }
        (void)::chmod(restricted.c_str(), S_IRWXU);
        (void)::rmdir(restricted.c_str());
        require(rejected, "inaccessible working directory should be rejected");
    }
#endif
}

void test_standard_descriptor_closures_and_no_leaks() {
    for (int mask = 1; mask < 8; ++mask) {
        const pid_t child = ::fork();
        require(child >= 0, "fork failed for standard-descriptor test");
        if (child == 0) {
            for (int fd = 0; fd < 3; ++fd) {
                if ((mask & (1 << fd)) != 0) (void)::close(fd);
            }
            const auto result = nox::Process::run(helper({"both", "closed-out", "closed-err"}));
            const bool valid = result.exit_code == 0 && result.standard_output == "closed-out" &&
                               result.standard_error == "closed-err";
            ::_exit(valid ? 0 : 1);
        }
        int status = 0;
        pid_t waited;
        do {
            waited = ::waitpid(child, &status, 0);
        } while (waited == -1 && errno == EINTR);
        require(waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
                "process capture should work with each combination of closed standard descriptors");
    }

    const std::size_t before = open_descriptor_count();
    for (int iteration = 0; iteration < 12; ++iteration)
        (void)nox::Process::run(helper({"exit", "0"}));
    require(open_descriptor_count() == before, "repeated runs should not leak file descriptors");
}

void expect_injected_error(nox::detail::ProcessFailurePoint point, std::size_t call_number,
                           int injected_code, const char* stage) {
    nox::detail::fail_on_call(point, call_number, injected_code);
    bool rejected = false;
    try {
        (void)nox::Process::run(helper({"exit", "0"}));
    } catch (const nox::ProcessError& error) {
        rejected = true;
        require(error.stage() == stage, "injected error should retain its operation stage");
        require(error.error_code() == injected_code, "injected error should retain its system code");
    }
    nox::detail::clear_failure();
    require(rejected, "injected system error should be reported");
}

void test_error_context_and_partial_pipe_cleanup() {
    const std::size_t before = open_descriptor_count();
    expect_injected_error(nox::detail::ProcessFailurePoint::pipe, 2, EMFILE, "pipe stderr");
    require(open_descriptor_count() == before, "second pipe failure should close the first pipe");
    expect_injected_error(nox::detail::ProcessFailurePoint::file_actions_init, 1, ENOMEM,
                          "posix_spawn_file_actions_init");
    expect_injected_error(nox::detail::ProcessFailurePoint::file_actions_adddup2, 1, EBADF,
                          "posix_spawn_file_actions_adddup2");
    expect_injected_error(nox::detail::ProcessFailurePoint::spawn, 1, EAGAIN, "spawn");
    expect_injected_error(nox::detail::ProcessFailurePoint::fcntl, 1, EIO, "configure_descriptors");
    expect_injected_error(nox::detail::ProcessFailurePoint::fcntl, 2, EIO, "configure_descriptors");
    expect_injected_error(nox::detail::ProcessFailurePoint::poll, 1, EIO, "poll");
    expect_injected_error(nox::detail::ProcessFailurePoint::read, 1, EIO, "read");
    require(open_descriptor_count() == before, "error paths should close all pipe descriptors");
    int status = 0;
    require(::waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD,
            "error paths should reap their direct children");
}

void test_wait_error_context() {
    expect_injected_error(nox::detail::ProcessFailurePoint::waitpid, 1, EIO, "waitpid");
}

void test_interrupted_calls_and_closed_streams() {
    for (const auto point : {nox::detail::ProcessFailurePoint::poll,
                             nox::detail::ProcessFailurePoint::read,
                             nox::detail::ProcessFailurePoint::waitpid}) {
        nox::detail::fail_on_call(point, 1, EINTR);
        const auto result = nox::Process::run(helper({"stdout", "retry"}));
        nox::detail::clear_failure();
        require(result.exit_code == 0 && result.standard_output == "retry",
                "interrupted calls should be retried");
    }

    const auto started = std::chrono::steady_clock::now();
    const auto result = nox::Process::run(helper({"close-streams"}));
    require(std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(200),
            "closed pipes should not stop waiting for the direct child");
    require(result.exit_code == 17 && !result.standard_output_incomplete &&
            !result.standard_error_incomplete, "closed pipes should not change the exit status");
}

void test_descendant_inherits_pipe() {
#if defined(__linux__)
    require(::prctl(PR_SET_CHILD_SUBREAPER, 1) == 0, "could not enable child subreaper");
#endif
    for (int scenario = 0; scenario < 3; ++scenario) {
        const char* stream = scenario == 0 ? "stdout" : "stderr";
        const auto before = open_descriptor_count();
        const auto started = std::chrono::steady_clock::now();
        auto spec = helper({"inherited-pipe", stream});
        if (scenario == 2) spec.arguments.push_back("busy");
        const auto result = nox::Process::run(spec);
        const auto elapsed = std::chrono::steady_clock::now() - started;
#if defined(__linux__)
        const pid_t descendant = static_cast<pid_t>(std::stoi(result.standard_output));
        int status = 0;
        pid_t waited;
        do {
            waited = ::waitpid(descendant, &status, 0);
        } while (waited == -1 && errno == EINTR);
        require(waited == descendant, "descendant should be reaped by the test");
#endif
        require(elapsed < std::chrono::milliseconds(1500),
                "descendant holding a pipe should not delay completion");
        require(result.termination == nox::ProcessTermination::exited && result.exit_code == 23,
                "direct child status should be preserved");
        require(result.standard_error.rfind("parent-error", 0) == 0, "direct child output should be captured");
        require(result.standard_output_incomplete == (scenario == 0) &&
                result.standard_error_incomplete == (scenario != 0),
                "only the inherited pipe should be marked incomplete");
        require(open_descriptor_count() == before, "inherited pipe should not leak descriptors");
    }
#if defined(__linux__)
    require(::prctl(PR_SET_CHILD_SUBREAPER, 0) == 0, "could not disable child subreaper");
#endif
}
}

int main() {
    try {
        run_case("execution and exit status", test_execution_and_exit_status);
        run_case("executable errors and PATH lookup", test_executable_errors_and_path_lookup);
        run_case("argv spacing and special characters", test_arguments_are_passed_without_shell_interpretation);
        run_case("stdout and stderr capture", test_output_capture_and_byte_counts);
        run_case("capture limits and dual-stream draining", test_capture_limits_keep_draining_both_streams);
        run_case("working-directory behavior", test_working_directory_behavior);
        run_case("standard descriptors and descriptor cleanup", test_standard_descriptor_closures_and_no_leaks);
        run_case("system error context and partial cleanup", test_error_context_and_partial_pipe_cleanup);
        run_case("wait error context", test_wait_error_context);
        run_case("interrupted calls and closed streams", test_interrupted_calls_and_closed_streams);
        run_case("descendant inherits a pipe", test_descendant_inherits_pipe);
        std::cout << "All NOX process tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
