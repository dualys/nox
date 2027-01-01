#pragma once

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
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
    using std::runtime_error::runtime_error;
};

class Process {
public:
    [[nodiscard]] static ProcessResult run(const ProcessSpec& spec);
};

} // namespace nox
