#pragma once

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace nox {

struct ProcessSpec {
    std::string executable;
    std::vector<std::string> arguments;
    std::optional<std::string> working_directory;
};

enum class ProcessTermination { exited, signaled };

struct ProcessResult {
    int process_id{-1};
    ProcessTermination termination{ProcessTermination::exited};
    int exit_code{-1};
    int signal_number{0};
    std::chrono::steady_clock::duration elapsed{};
    std::string standard_output;
    std::string standard_error;
};

class ProcessError : public std::runtime_error {
public:
    explicit ProcessError(std::string message, std::string stage = {}, int error_code = 0)
        : std::runtime_error(std::move(message)),
          stage_(std::move(stage)),
          error_code_(error_code) {}

    [[nodiscard]] const std::string& stage() const noexcept { return stage_; }
    [[nodiscard]] int error_code() const noexcept { return error_code_; }

private:
    std::string stage_;
    int error_code_{0};
};

class Process {
public:
    [[nodiscard]] static ProcessResult run(const ProcessSpec& spec);
};

} // namespace nox
