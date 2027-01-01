#include "nox/process.hpp"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
void usage(std::ostream& out) {
    out << "Usage:\n"
           "  nox run [--report FILE] -- PROGRAM [ARGUMENT ...]\n\n"
           "Execute PROGRAM directly. No shell is started implicitly.\n"
           "When --report is provided, write a JSON execution report to FILE.\n";
}

std::string json_string(const std::string& value) {
    std::ostringstream out;
    out << '"';
    for (unsigned char ch : value) {
        switch (ch) {
        case '"': out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\b': out << "\\b"; break;
        case '\f': out << "\\f"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (ch < 0x20) {
                const char* hex = "0123456789abcdef";
                out << "\\u00" << hex[ch >> 4] << hex[ch & 0x0f];
            } else {
                out << static_cast<char>(ch);
            }
        }
    }
    out << '"';
    return out.str();
}

std::string platform_name() {
#if defined(__FreeBSD__)
    return "FreeBSD";
#elif defined(__linux__)
    return "Linux";
#elif defined(__NetBSD__)
    return "NetBSD";
#elif defined(__OpenBSD__)
    return "OpenBSD";
#elif defined(__DragonFly__)
    return "DragonFly BSD";
#elif defined(__APPLE__)
    return "macOS";
#else
    return "unknown";
#endif
}

std::string architecture_name() {
#if defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__aarch64__)
    return "aarch64";
#elif defined(__i386__)
    return "i386";
#elif defined(__arm__)
    return "arm";
#else
    return "unknown";
#endif
}

std::string utc_now() {
    const std::time_t now = std::time(nullptr);
    std::tm value{};
#if defined(_WIN32)
    gmtime_s(&value, &now);
#else
    gmtime_r(&now, &value);
#endif
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &value);
    return buffer;
}

bool write_report(const std::string& path, const nox::ProcessSpec& spec,
                  const nox::ProcessResult& result, const std::string& started_at) {
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;
    const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(result.elapsed).count();
    file << "{\n"
         << "  \"tool\": \"NOX\",\n"
         << "  \"schema_version\": 1,\n"
         << "  \"operation\": \"run\",\n"
         << "  \"started_at\": " << json_string(started_at) << ",\n"
         << "  \"platform\": " << json_string(platform_name()) << ",\n"
         << "  \"architecture\": " << json_string(architecture_name()) << ",\n"
         << "  \"command\": " << json_string(spec.executable) << ",\n"
         << "  \"arguments\": [";
    for (std::size_t i = 0; i < spec.arguments.size(); ++i) {
        if (i != 0) file << ", ";
        file << json_string(spec.arguments[i]);
    }
    file << "],\n"
         << "  \"process_id\": " << result.process_id << ",\n"
         << "  \"status\": " << json_string(
                result.termination == nox::ProcessTermination::exited && result.exit_code == 0
                    ? "success" : "failure") << ",\n"
         << "  \"termination\": " << json_string(
                result.termination == nox::ProcessTermination::exited ? "exited" : "signaled") << ",\n"
         << "  \"exit_code\": ";
    if (result.termination == nox::ProcessTermination::exited) file << result.exit_code;
    else file << "null";
    file << ",\n  \"signal_number\": ";
    if (result.termination == nox::ProcessTermination::signaled) file << result.signal_number;
    else file << "null";
    file << ",\n"
         << "  \"duration_ms\": " << duration << ",\n"
         << "  \"stdout_bytes\": " << result.standard_output_bytes << ",\n"
         << "  \"stderr_bytes\": " << result.standard_error_bytes << ",\n"
         << "  \"stdout_truncated\": " << (result.standard_output_truncated ? "true" : "false") << ",\n"
         << "  \"stderr_truncated\": " << (result.standard_error_truncated ? "true" : "false") << ",\n"
         << "  \"stdout_incomplete\": " << (result.standard_output_incomplete ? "true" : "false") << ",\n"
         << "  \"stderr_incomplete\": " << (result.standard_error_incomplete ? "true" : "false") << ",\n"
         << "  \"stdout\": " << json_string(result.standard_output) << ",\n"
         << "  \"stderr\": " << json_string(result.standard_error) << "\n"
         << "}\n";
    return static_cast<bool>(file);
}

const char* error_name(int code) {
    switch (code) {
    case ENOENT: return "ENOENT";
    case EACCES: return "EACCES";
    case ENOTDIR: return "ENOTDIR";
    case E2BIG: return "E2BIG";
    case ENOMEM: return "ENOMEM";
    case ENOEXEC: return "ENOEXEC";
    case EINVAL: return "EINVAL";
    default: return "UNKNOWN";
    }
}

bool write_error_report(const std::string& path, const nox::ProcessSpec& spec,
                        const nox::ProcessError& error, const std::string& started_at) {
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;

    file << "{\n"
         << "  \"tool\": \"NOX\",\n"
         << "  \"schema_version\": 1,\n"
         << "  \"operation\": \"run\",\n"
         << "  \"started_at\": " << json_string(started_at) << ",\n"
         << "  \"platform\": " << json_string(platform_name()) << ",\n"
         << "  \"architecture\": " << json_string(architecture_name()) << ",\n"
         << "  \"command\": " << json_string(spec.executable) << ",\n"
         << "  \"arguments\": [";
    for (std::size_t i = 0; i < spec.arguments.size(); ++i) {
        if (i != 0) file << ", ";
        file << json_string(spec.arguments[i]);
    }
    file << "],\n"
         << "  \"process_id\": null,\n"
         << "  \"status\": \"error\",\n"
         << "  \"termination\": \"not_started\",\n"
         << "  \"exit_code\": null,\n"
         << "  \"signal_number\": null,\n"
         << "  \"duration_ms\": 0,\n"
         << "  \"stdout_bytes\": 0,\n"
         << "  \"stderr_bytes\": 0,\n"
         << "  \"stdout_truncated\": false,\n"
         << "  \"stderr_truncated\": false,\n"
         << "  \"stdout_incomplete\": false,\n"
         << "  \"stderr_incomplete\": false,\n"
         << "  \"stdout\": \"\",\n"
         << "  \"stderr\": \"\",\n"
         << "  \"error\": {\n"
         << "    \"stage\": " << json_string(error.stage().empty() ? "process" : error.stage()) << ",\n"
         << "    \"code\": " << error.error_code() << ",\n"
         << "    \"code_name\": " << json_string(error_name(error.error_code())) << ",\n"
         << "    \"message\": " << json_string(error.what()) << "\n"
         << "  }\n"
         << "}\n";
    return static_cast<bool>(file);
}
}

int main(int argc, char* argv[]) {
    if (argc >= 2 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        usage(std::cout);
        return EXIT_SUCCESS;
    }
    if (argc < 4 || std::string(argv[1]) != "run") {
        usage(std::cerr);
        return EXIT_FAILURE;
    }

    std::string report_path;
    int separator = 2;
    while (separator < argc && std::string(argv[separator]) != "--") {
        if (std::string(argv[separator]) == "--report" && separator + 1 < argc) {
            report_path = argv[separator + 1];
            separator += 2;
        } else {
            usage(std::cerr);
            return EXIT_FAILURE;
        }
    }
    if (separator + 1 >= argc) {
        usage(std::cerr);
        return EXIT_FAILURE;
    }

    nox::ProcessSpec spec;
    spec.executable = argv[separator + 1];
    for (int i = separator + 2; i < argc; ++i) spec.arguments.emplace_back(argv[i]);

    const std::string started_at = utc_now();
    try {
        const auto result = nox::Process::run(spec);
        std::cout << result.standard_output;
        std::cerr << result.standard_error;
        if (result.standard_output_incomplete || result.standard_error_incomplete)
            std::cerr << "NOX: output capture incomplete (a pipe remained open after process exit)\n";
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(result.elapsed).count();
        std::cerr << "NOX: PID " << result.process_id << ", " << ms << " ms";
        int exit_status = EXIT_FAILURE;
        if (result.termination == nox::ProcessTermination::exited) {
            std::cerr << ", exit " << result.exit_code << '\n';
            exit_status = result.exit_code;
        } else {
            std::cerr << ", signal " << result.signal_number << '\n';
            exit_status = 128 + result.signal_number;
        }
        if (!report_path.empty()) {
            if (!write_report(report_path, spec, result, started_at)) {
                std::cerr << "nox: cannot write report: " << report_path << '\n';
                return EXIT_FAILURE;
            }
            std::cerr << "NOX: report written to " << report_path << '\n';
        }
        return exit_status;
    } catch (const nox::ProcessError& error) {
        std::cerr << "nox: " << error.what() << '\n';
        if (!report_path.empty()) {
            if (!write_error_report(report_path, spec, error, started_at)) {
                std::cerr << "nox: cannot write error report: " << report_path << '\n';
            } else {
                std::cerr << "NOX: error report written to " << report_path << '\n';
            }
        }
        return EXIT_FAILURE;
    } catch (const std::exception& error) {
        std::cerr << "nox: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
