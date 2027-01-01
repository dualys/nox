# NOX

[![CI](https://github.com/dualys/nox/actions/workflows/ci.yml/badge.svg)](https://github.com/dualys/nox/actions/workflows/ci.yml)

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

On OpenBSD, `posix_spawnp` reports errors after creating the child (including an executable not found) as exit status 127, not as a launch error. This cannot be distinguished from a program that itself exits 127.

The capture limit can be adjusted by library callers through `ProcessSpec::max_capture_bytes_per_stream`. The CLI currently uses the safe default.

Once NOX detects that the launched process has exited, it drains its pipes for up to 200 ms. If a descendant keeps a pipe open, NOX closes it and marks that stream's capture as incomplete (`standard_output_incomplete` / `standard_error_incomplete` in the library, `stdout_incomplete` / `stderr_incomplete` in reports). Byte counts describe only the data actually read. The CLI also emits a warning. NOX does not terminate or supervise descendants, and this limit is not a timeout for a process that is still running.

## Build

Requirements: CMake 3.20+, a C++20 compiler, and a POSIX platform.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

GCC and Clang builds enable `-Wall`, `-Wextra`, and `-Wpedantic` without treating warnings as errors. Tests use a small helper executable built with the project; they do not require network access or external test frameworks.

## CI coverage

GitHub Actions runs the build and CTest suite on hosted Ubuntu and macOS runners, and in separate virtual machines for FreeBSD 15, OpenBSD, NetBSD, and DragonFly BSD using `vmactions`. These BSD jobs run on an Ubuntu host; GitHub does not provide native hosted BSD runners. The workflows are configured coverage, not a claim that every platform has passed: a platform is validated for a change only when its corresponding CI job completes successfully. A local run validates only the system on which it was executed. Windows and other BSD variants are not currently covered.

## Usage

Run a command directly:

```sh
./build/nox run -- uname -a
```

Write an execution report:

```sh
./build/nox run --report reports/build.json -- cmake --build build
```

The command after `--` is executed directly. No shell expansion, pipes, redirections, or command chaining are performed. The child process inherits stdin; stdout and stderr are captured and replayed to the terminal when it finishes.

## Principles

1. Explicit execution: argv is the default; shell use requires an explicit mode.
2. Observable outcomes: exit codes and signal termination are distinguished.
3. Portable core: platform-specific behavior belongs behind small backend boundaries.
4. Incremental scope: each milestone must build, run, and be testable before the next subsystem is added.

See [LICENSE](LICENSE).
