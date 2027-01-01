# NOX

**NOX** is a native process execution and orchestration engine for Unix-like systems.

The initial target is a small, reliable C++20 foundation for Linux and BSD systems.

## Goals

- Execute processes directly through argv by default (no implicit shell).
- Capture stdout and stderr independently without pipe deadlocks.
- Bound in-memory output capture while continuing to drain child pipes.
- Produce machine-readable JSON execution reports.
- Group executions into inspectable sessions in a later milestone.
- Support sequential execution by default and bounded parallel execution when dependencies permit.
- Keep optional integrations, including a future Hamon backend, separate from the standalone runtime.

## Current milestone: bounded process capture and reports

NOX launches one process with `posix_spawnp`, captures stdout and stderr concurrently, waits for completion, and records the result. Each stream is retained up to 8 MiB by default. Bytes beyond the limit are still drained from the pipe, preventing a full pipe from blocking the child, but are not stored in memory. The result and JSON report expose total observed byte counts and per-stream truncation flags.

The capture limit can be adjusted by library callers through `ProcessSpec::max_capture_bytes_per_stream`. The CLI currently uses the safe default.

## Build

Requirements: CMake 3.20+, a C++20 compiler, and a POSIX platform.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

## Usage

Run a command directly:

```sh
./build/nox run -- /usr/bin/uname -a
```

Write an execution report:

```sh
./build/nox run --report reports/build.json -- /usr/bin/cmake --build build
```

The command after `--` is executed directly. No shell expansion, pipes, redirections, or command chaining are performed. The child process inherits stdin; stdout and stderr are captured and replayed to the terminal when it finishes.

## Principles

1. Explicit execution: argv is the default; shell use requires an explicit mode.
2. Observable outcomes: exit codes and signal termination are distinguished.
3. Portable core: platform-specific behavior belongs behind small backend boundaries.
4. Incremental scope: each milestone must build, run, and be testable before the next subsystem is added.

See [LICENSE](LICENSE).
