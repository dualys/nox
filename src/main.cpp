#include "nox/process.hpp"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

namespace {
void usage(std::ostream& out) {
    out << "Usage:\n  nox run -- PROGRAM [ARGUMENT ...]\n\n"
           "Execute PROGRAM directly. No shell is started implicitly.\n";
}
}

int main(int argc, char* argv[]) {
    if (argc >= 2 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        usage(std::cout);
        return EXIT_SUCCESS;
    }
    if (argc < 4 || std::string(argv[1]) != "run" || std::string(argv[2]) != "--") {
        usage(std::cerr);
        return EXIT_FAILURE;
    }

    nox::ProcessSpec spec;
    spec.executable = argv[3];
    for (int i = 4; i < argc; ++i) spec.arguments.emplace_back(argv[i]);

    try {
        const auto result = nox::Process::run(spec);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(result.elapsed).count();
        std::cout << "PID: " << result.process_id << '\n' << "Duration: " << ms << " ms\n";
        if (result.termination == nox::ProcessTermination::exited) {
            std::cout << "Exit code: " << result.exit_code << '\n';
            return result.exit_code;
        }
        std::cout << "Terminated by signal: " << result.signal_number << '\n';
        return 128 + result.signal_number;
    } catch (const std::exception& error) {
        std::cerr << "nox: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
