#include "nox/process.hpp"

#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main() {
    try {
        nox::ProcessSpec good;
        good.executable = "/usr/bin/true";
        const auto success = nox::Process::run(good);
        require(success.termination == nox::ProcessTermination::exited, "true should exit normally");
        require(success.exit_code == 0, "true should return 0");
        require(success.process_id > 0, "PID should be positive");

        nox::ProcessSpec bad_exit;
        bad_exit.executable = "/usr/bin/false";
        const auto failure = nox::Process::run(bad_exit);
        require(failure.termination == nox::ProcessTermination::exited, "false should exit normally");
        require(failure.exit_code == 1, "false should return 1");

        nox::ProcessSpec output;
        output.executable = "/usr/bin/printf";
        output.arguments = {"hello-noX"};
        const auto captured = nox::Process::run(output);
        require(captured.standard_output == "hello-noX", "stdout should be captured");
        require(captured.standard_error.empty(), "stderr should be empty");

        nox::ProcessSpec error_output;
        error_output.executable = "/bin/sh";
        error_output.arguments = {"-c", "printf problem >&2; exit 7"};
        const auto error_result = nox::Process::run(error_output);
        require(error_result.standard_error == "problem", "stderr should be captured");
        require(error_result.exit_code == 7, "child exit code should be preserved");

        nox::ProcessSpec invalid;
        bool rejected = false;
        try { (void)nox::Process::run(invalid); }
        catch (const nox::ProcessError&) { rejected = true; }
        require(rejected, "empty executable should be rejected");

        nox::ProcessSpec missing;
        missing.executable = "/definitely/not/a/real/nox-test-program";
        bool missing_rejected = false;
        try {
            (void)nox::Process::run(missing);
        } catch (const nox::ProcessError& error) {
            missing_rejected = true;
            require(error.stage() == "spawn", "missing executable should identify the spawn stage");
            require(error.error_code() == ENOENT, "missing executable should preserve ENOENT");
        }
        require(missing_rejected, "missing executable should be rejected");

        std::cout << "All NOX process tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
