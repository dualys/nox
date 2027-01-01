#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <signal.h>
#include <string>
#include <unistd.h>

namespace {
bool write_all(int fd, const char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t written = ::write(fd, data, size);
        if (written > 0) {
            data += written;
            size -= static_cast<std::size_t>(written);
        } else if (written == -1 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

bool write_repeated(int fd, char value, std::size_t size) {
    char buffer[4096];
    std::memset(buffer, value, sizeof(buffer));
    while (size > 0) {
        const std::size_t amount = size < sizeof(buffer) ? size : sizeof(buffer);
        if (!write_all(fd, buffer, amount)) return false;
        size -= amount;
    }
    return true;
}
}

int main(int argc, char** argv) {
    if (argc < 2) return 90;
    const std::string mode = argv[1];
    if (mode == "exit") return argc > 2 ? std::atoi(argv[2]) : 0;
    if (mode == "close-streams") {
        (void)::close(STDOUT_FILENO);
        (void)::close(STDERR_FILENO);
        (void)::usleep(300000);
        return 17;
    }
    if (mode == "signal") {
        const int signal_number = argc > 2 ? std::atoi(argv[2]) : 0;
        if (signal_number <= 0 || ::raise(signal_number) != 0) return 91;
        return 92;
    }
    if (mode == "inherited-pipe" && argc > 2) {
        if (!write_all(STDERR_FILENO, "parent-error", 12)) return 102;
        const pid_t child = ::fork();
        if (child == -1) return 101;
        if (child == 0) {
            if (std::string(argv[2]) == "stdout") (void)::close(STDERR_FILENO);
            else (void)::close(STDOUT_FILENO);
            if (argc > 3 && std::string(argv[3]) == "busy") {
                (void)::usleep(50000);
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (std::chrono::steady_clock::now() < deadline) {
                    if (!write_repeated(STDERR_FILENO, 'e', 4096)) ::_exit(0);
                }
                ::_exit(0);
            }
            (void)::sleep(2);
            ::_exit(0);
        }
        const std::string pid = std::to_string(child);
        return write_all(STDOUT_FILENO, pid.data(), pid.size()) ? 23 : 102;
    }
    if (mode == "stdout" && argc > 2)
        return write_all(STDOUT_FILENO, argv[2], std::strlen(argv[2])) ? 0 : 93;
    if (mode == "stderr" && argc > 2)
        return write_all(STDERR_FILENO, argv[2], std::strlen(argv[2])) ? 0 : 94;
    if (mode == "both" && argc > 3) {
        return write_all(STDOUT_FILENO, argv[2], std::strlen(argv[2])) &&
               write_all(STDERR_FILENO, argv[3], std::strlen(argv[3])) ? 0 : 95;
    }
    if (mode == "bulk" && argc > 2) {
        const auto size = static_cast<std::size_t>(std::strtoull(argv[2], nullptr, 10));
        constexpr std::size_t chunk_size = 4096;
        for (std::size_t remaining = size; remaining > 0;) {
            const std::size_t amount = remaining < chunk_size ? remaining : chunk_size;
            if (!write_repeated(STDOUT_FILENO, 'o', amount) ||
                !write_repeated(STDERR_FILENO, 'e', amount)) return 96;
            remaining -= amount;
        }
        return 0;
    }
    if (mode == "args") {
        for (int index = 2; index < argc; ++index) {
            if (!write_all(STDOUT_FILENO, argv[index], std::strlen(argv[index])) ||
                !write_all(STDOUT_FILENO, "\n", 1)) return 97;
        }
        return 0;
    }
    if (mode == "cwd") {
        char path[4096];
        if (::getcwd(path, sizeof(path)) == nullptr) return 98;
        return write_all(STDOUT_FILENO, path, std::strlen(path)) ? 0 : 99;
    }
    return 100;
}