# NOX

**NOX** is a native process execution and orchestration engine for Unix-like systems.

The initial target is a small, reliable C++20 foundation for Linux and FreeBSD.

## Goals

- Execute processes directly through argv by default (no implicit shell).
- Make shell execution an explicit choice.
- Capture stdin, stdout, and stderr independently.
- Group executions into inspectable sessions.
- Support sequential execution by default and bounded parallel execution when dependencies permit.
- Keep temporary session data separate from explicitly exported archives.

## First milestone

The first increment implements one native process using `posix_spawnp`, waits for completion, and reports its PID, elapsed time, exit code, or terminating signal. Stream capture, session storage, workflow parsing, scheduling, and TUI are deliberately deferred.

## Build

Requirements: CMake 3.20+, a C++20 compiler, and a POSIX platform.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

## Usage

```sh
./build/nox run -- /usr/bin/uname -a
./build/nox run -- /usr/bin/cmake --version
```

The command after `--` is executed directly. No shell expansion, pipes, redirections, or command chaining are performed.

## Principles

1. Explicit execution: argv is the default; shell use requires an explicit mode.
2. Observable outcomes: exit codes and signal termination are distinguished.
3. Portable core: platform-specific behavior belongs behind small backend boundaries.
4. Incremental scope: each milestone must build, run, and be testable before the next subsystem is added.

See [LICENSE](LICENSE).
