<div align="center">

# ⚡ NOX

**Native process execution and orchestration engine for Unix-like systems.**

[![CI](https://github.com/dualys/nox/actions/workflows/ci.yml/badge.svg)](https://github.com/dualys/nox/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)
![CMake](https://img.shields.io/badge/CMake-3.20%2B-064F8C)
![Platforms](https://img.shields.io/badge/Linux%20%7C%20macOS%20%7C%20BSD-lightgrey)
![Dependencies](https://img.shields.io/badge/external%20dependencies-0-brightgreen)

</div>

---

## ✨ Highlights

- 🚀 **Direct execution through argv**: no implicit shell.
- 📥 **Independent stdout and stderr capture**, with no pipe deadlocks.
- 🧮 **Bounded in-memory capture** (8 MiB per stream by default) while still draining the pipes.
- 🧾 Machine-readable **JSON reports**.
- 🧩 **Portable core**: platform-specific code stays behind small boundaries.
- 📦 **Zero external dependencies**: only the C++ standard library and the POSIX API.

## 🧠 How it works

```text
 nox run -- <command> [args...]
        │
        ▼
 ┌──────────────┐   posix_spawnp    ┌────────────────┐
 │  CLI (main)  │ ────────────────▶ │ child process │
 └──────┬───────┘                   └───┬────────┬───┘
        │ nox_core (process.cpp)     stdout     stderr
        │                              │          │
        ▼                              ▼          ▼
   poll() multiplexes both pipes ─▶ bounded buffers (8 MiB)
        │
        ▼  waitpid → exit / signal
 result ─▶ replay to terminal ─▶ JSON report (--report)
```

1. **Launch**: the command is started with `posix_spawnp` directly from argv. No shell expansion, pipes, redirections, or command chaining are performed. The child inherits stdin.
2. **Capture**: stdout and stderr are read concurrently via `poll`. Each stream is retained up to 8 MiB. Beyond that, bytes are still read (the child never blocks on a full pipe) but not stored. Total byte counts and truncation flags (`*_truncated`) are exposed.
3. **Process exit**: NOX distinguishes a normal exit (exit code) from termination by signal.
4. **Final drain**: once the child has exited, the pipes are drained for up to 200 ms. If a descendant keeps a pipe open, NOX closes it and marks the stream as incomplete (`stdout_incomplete` / `stderr_incomplete`) with a warning. NOX does not supervise or terminate descendants, and this limit is not a timeout.
5. **Output**: captured output is replayed to the terminal, then a JSON report is written if requested.

`nox` exit status: the process's exit code, or `128 + signal number` if it was killed by a signal.

> ℹ️ **OpenBSD**: `posix_spawnp` reports some errors (including executable not found) after the child is created, as exit status 127. This cannot be distinguished from a program that itself exits 127.

Library callers can adjust the capture limit through `ProcessSpec::max_capture_bytes_per_stream`; the CLI uses the default.

## 📦 General dependencies

NOX uses **no third-party libraries** or test frameworks: everything comes from the toolchain and the operating system.

| Category | Required | Purpose |
|---|---|---|
| Build | [CMake](https://cmake.org) ≥ 3.20 | Configuration, build, CTest |
| Compiler | C++20 (GCC, Clang, …) | The project requires `cxx_std_20` |
| System | POSIX platform (Linux, macOS, BSD) | `posix_spawn`, `poll`, `waitpid`, `fcntl`, `signal` |
| Library | C++ standard library (`<string>`, `<vector>`, `<chrono>`, `<optional>`, `<filesystem>`, …) | Data structures and time |
| Tests | None (helper executable built with the project) | No network or external framework |
| CI | GitHub Actions + `vmactions` | BSD virtual machines |

Note: with GCC < 9, the tests link against `stdc++fs`. Windows is not supported.

### Installing prerequisites

```sh
# Debian / Ubuntu
sudo apt install build-essential cmake

# macOS
brew install cmake

# FreeBSD
pkg install cmake
```

## 🔨 Build and test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

GCC and Clang builds enable `-Wall -Wextra -Wpedantic` without treating warnings as errors.

Install: `cmake --install build` (installs the `nox` binary into `bin`).

## 🚀 Usage

Run a command:

```sh
./build/nox run -- uname -a
```

Write an execution report:

```sh
./build/nox run --report reports/build.json -- cmake --build build
```

### JSON report

Main fields (`schema_version`: 1):

| Field | Description |
|---|---|
| `tool`, `operation`, `started_at` | Execution metadata |
| `platform`, `architecture` | Runtime environment |
| `command`, `arguments` | Executed command |
| `process_id` | PID (`null` if not started) |
| `status` | `success`, `failure`, or `error` |
| `termination` | `exited`, `signaled`, or `not_started` |
| `exit_code`, `signal_number` | Exit code or signal |
| `duration_ms` | Duration |
| `stdout_bytes`, `stderr_bytes` | Bytes actually read |
| `stdout_truncated`, `stderr_truncated` | Capture exceeded the limit |
| `stdout_incomplete`, `stderr_incomplete` | Pipe kept open by a descendant |
| `stdout`, `stderr` | Captured output |

## ✅ CI coverage

GitHub Actions runs the build and CTest suite on Ubuntu and macOS, and in virtual machines for FreeBSD 15, OpenBSD, NetBSD, and DragonFly BSD (`vmactions`, Ubuntu host). A platform is validated for a change only when its CI job succeeds; a local run validates only the system it was executed on.

## 🗺️ Roadmap

- Inspectable execution sessions.
- Sequential execution by default, bounded parallel execution when dependencies permit.
- Optional integrations (including a future Hamon backend), kept separate from the standalone runtime.

## 🧭 Principles

1. **Explicit execution**: argv is the default; shell use requires an explicit mode.
2. **Observable outcomes**: exit codes and signal termination are distinguished.
3. **Portable core**: platform-specific behavior stays behind small backends.
4. **Incremental scope**: each milestone must build, run, and be testable before the next.

## 📄 License

See [LICENSE](LICENSE).
