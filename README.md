strandwire
====

English | [한국어](README.ko.md)

[![CI](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml/badge.svg)](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

A multithreaded TCP chat server and two clients, built on standalone asio and C++20 coroutines.
It runs on Windows, Linux and macOS.

- Stack: standalone asio 1.38.2, C++20 coroutines, protobuf 3.21.12, spdlog 1.17.0, CMake 3.21+
- Verified on: Windows (MSVC), Linux (g++ 11), macOS (Apple clang 21)
- Protocol: length-prefixed framing (LPN) with a protobuf body

Design highlights
---

**Concurrency**

- One shard per worker thread: its own `io_context` and its own sessions. Session code needs no strand and no lock.
- Chat rooms of up to 300, and a list of the rooms that exist. Each room is owned by one shard, which orders its
  joins, leaves and lines.
- A room's line is one post per shard that has members. Each shard queues the packet on its members and writes them
  in one flush. All recipients share one encoded buffer.
- A session whose send queue would exceed 1 MiB (or 4096 frames) is closed, so a slow reader cannot grow server
  memory without limit.
- Closing a session while a write was in flight crashed about one run in five. The fix has a regression test that
  provokes the race 100 times (`test_close_during_write`).

**Protocol**

- Big-endian, assembled byte by byte. No struct memcpy.
- Tunnels: one logical channel per server type over a single TCP connection.
- A msgid is the FNV-1a hash of the protobuf message name. There is no hand-maintained id table.
- `wire_test` checks the byte examples in `docs/protocol.md` against the implementation.
- Strings must be valid UTF-8. The server rejects anything else.

**Operation and build**

- Start-up is split into phases. A failure tears down only what came up and returns a distinct exit code.
  The server accepts nothing until every phase is up.
- CI builds and tests on Windows, Linux and macOS.
- The CMake build and the hand-maintained Visual Studio solution are kept in step by a test (`check_vs_sync`).

Performance
---

1000 sessions, every session in one room. The server sends each chat line to all 1000, so the offered load is
1000² messages per interval. Linux, Release build, server with 4 threads:

| Offered msg/s | Client processes | Delivered msg/s | Latency p50 | Latency p99 | Sessions still connected |
|---|---|---|---|---|---|
| 500k | 8 | 482,490 | 0.6 ms | 2.3 ms | 1000 |
| 1M | 8 | 963,501 | 1.1 ms | 3.9 ms | 1000 |
| 2M | 8 | 1,925,410 | 2.5 ms | 6.2 ms | 1000 |
| 4M | 8 | 3,844,910 | 5.7 ms | 30.8 ms | 1000 |
| 6M | 16 | 5,553,250 | 5.5 ms | 18.3 ms | 1000 |
| 8M | 16 | 5,552,030 | 422.6 ms | 1,671.2 ms | 613 |

![Delivered vs offered load at 1000 sessions](docs/benchmark-1000-sessions.svg)

- Measured with one global chat, before rooms existed. One room of 1000 gives the same numbers now, and 10 rooms
  of about 100 carry 1M at p50 1.2 ms ([chat rooms](docs/benchmark.md#results-linux-chat-rooms)).
- Up to 6M the server keeps every session. At 8M send queues overflow and it closes sessions.
- Above 4M, 8 client processes run out of CPU, so the load is split over 16.
- Measured on one machine over loopback: Intel i9-13900HX laptop, Ubuntu 22.04 on WSL2.
- 77% of server CPU is inside the kernel's `writev` (perf profile at 1M).
- On macOS the server keeps every session at 500k. Above it, more than one thread loses most sessions on loopback.
  The limit is in the macOS kernel, not the CPU or the server code.
- With one thread it keeps every session up to 4M; Rust tokio keeps them up to 1M and Go loses some at 500k.
  With 4 threads Rust and Go also keep every session up to 4M. Loopback widens the one-thread gap: the server
  also pays for waking its clients, and Rust's spread-out writes wake them far more often
  ([comparison](docs/benchmark.md#comparison-with-other-implementations)).

Method, all thread counts and the macOS results: [`docs/benchmark.md`](docs/benchmark.md).

Components
---

| Name | What it is |
|---|---|
| `LogLib` | Wrapper around spdlog's asynchronous logger |
| `ProtoLib` | `.proto` files and generated code |
| `ServerLib` | Server logic (asio, one `io_context` per thread) |
| `NetworkServer` | Server executable |
| `NetworkClient` | Interactive console client |
| `DummyClient` | Load-test client |
| `common/lpn` | Wire protocol implementation (header-only) |
| `tests` | `wire_test` (byte level), `smoke_test` (in-process end to end), `app_test` (settings and start-up phases) |

Build
---

```
git submodule update --init --recursive
cmake --preset windows-msvc    # or linux / macos
cmake --build --preset windows-msvc
ctest --preset windows-msvc
```

- On Windows the Ninja preset needs a Visual Studio developer command prompt.
- The first build compiles protobuf from source and takes a few extra minutes.

Visual Studio (Windows)
---

1. On a new PC, build protobuf and libzmq once:
   ```
   powershell -ExecutionPolicy Bypass -File third_party\wirecore\tools\build_protobuf.ps1
   powershell -ExecutionPolicy Bypass -File third_party\wirecore\tools\build_zmq.ps1
   ```
2. Open `strandwire.sln` in VS 2022 or later.

- Configurations: `Debug|x64`, `Release|x64`. Output: `build\vs\<Configuration>\bin\`.
- Shared settings: `strandwire.config.props`, `strandwire.props`.
- The solution is maintained by hand, not generated by CMake. When you add or remove a source
  file, update the vcxproj and `CMakeLists.txt` together. The CTest `check_vs_sync` fails if they
  differ.

Run
---

```
NetworkServer --sid 0.0.11.1 --config lobby_config.json   # ESC or Ctrl+C stops it
NetworkClient 127.0.0.1 10000 <name>
DummyClient --ip 127.0.0.1 --port 10000 --session 100 --duration 10
```

The server's command line names the instance (`--ip`, `--sid`) and its environment file (`--config`); the file
holds port, threads, timeout, room size and log settings. See `NetworkServer/lobby_config.example.json`. Without a file it
listens on port 10000. The clients accept `--log-level <level>` and `--log-dir <folder>` (no file log by default).

Status and limitations
---

This is a personal project. It is not ready for production use.

- No authentication and no encryption. A login is only a name.
- One process acts as both gateway and lobby.
- A room is only a member set: no member list, owner, password or history. A session is in one room at a time.
- On Windows a second server on the same port starts without an error.
Planned: a Godot client, and a separate gateway process.

Documents
---

| Document | Contents |
|---|---|
| `docs/architecture.md` | Projects, wire protocol summary, thread model, session and server lifecycles, tests |
| `docs/build.md` | Building on each OS (CMake, Visual Studio solution, protobuf), running the executables |
| `docs/startup.md` | Server start-up, failure and stop as sequence diagrams, with a real start-up log |
| `docs/protocol.md` | Protocol: byte layout, messages, examples, design decisions, change guide |
| `docs/benchmark.md` | Load measurements, how to run them, and what they do and do not show |
| `docs/specs/2026-09-17-asio-cmake-migration-design.md` | asio/CMake migration design and the alternatives considered |

Every document has a Korean mirror next to it (`*.ko.md`). Code comments are English followed by Korean.

Dependencies
---

| Library | Version | License | How |
|---|---|---|---|
| asio (standalone) | 1.38.2 | BSL-1.0 | git submodule, header-only |
| protobuf | 3.21.12 | BSD-3-Clause | git submodule, built from source |
| spdlog | 1.17.0 | MIT | git submodule, header-only |

Origin and license
---

- 2020: a reduced rewrite of zeliard/EasyGameServer (MIT), using WinSock2 overlapped I/O and APC.
- 2026: the server was rewritten from scratch on asio and CMake. The load-test client's behaviour is inherited
  from the 2020 version.

MIT License. See `LICENSE`. The EasyGameServer notice is in `NOTICE`.
