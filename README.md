strandwire
====

English | [한국어](README.ko.md)

[![CI](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml/badge.svg)](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

A TCP chat service in two server processes, and two clients, built on standalone asio and C++20 coroutines.
It runs on Windows, Linux and macOS.

```
clients -- TCP, length-prefixed protobuf --> GatewayServer -- ZeroMQ --> ChatServer
                                             connections,                login, rooms,
                                             framing, limits             chat
```

- `ChatServer` and the clients are in this repository.
- `GatewayServer` and the server framework are in [wirecore](https://github.com/ewanshin/wirecore), my library of the
  server code that does not depend on the application. It is a git submodule here (`third_party/wirecore`), and
  building strandwire builds both servers.
- Stack: standalone asio 1.38.2, C++20 coroutines, ZeroMQ (libzmq 4.3.5), protobuf 3.21.12, spdlog 1.17.0, CMake 3.21+
- Verified on: Windows (MSVC), Linux (g++ 11), macOS (Apple clang 21)

Design highlights
---

**Chat service (`ChatLib`, this repository)**

- One shard per thread, with its own `io_context` and its own sessions. Session and room code needs no mutex.
- Each room is owned by one shard, which orders its joins, leaves and lines. Every member sees them in the same order.
- One line to a room costs one record per shard and gateway that has members, whatever the member count.
- A login survives a closed tunnel for 30 seconds, so a client can reopen it on the same connection without logging in
  again.
- Messages that cross shards carry a ticket, so an answer to a join that was abandoned meanwhile is dropped.

**Gateway and link (wirecore)**

- The gateway forwards client messages without parsing them. A new chat message needs no change there.
- Tunnels: one logical channel per server type over a single TCP connection. The gateway picks a live backend.
- Records to a backend go out in batches, and frames to a client up to 64 per `writev`. All recipients of a line on a
  gateway shard share one encoded buffer.
- A client whose send queue would exceed 1 MiB (or 4096 frames) is closed, so a slow reader cannot grow server memory
  without limit.
- When `ChatServer` stops, the gateway keeps the client connections, and a client can log in again once it is back.

**Tests and build**

- `load_test` runs the real gateway and chat service in one process: a client that stops reading, 40 clients chatting at
  once, a close during a write 100 times, random frames.
- `contract_gateway_test` checks the replies of `docs/protocol.md` seen only from a client, and `wire_test` checks its
  byte examples.
- Start-up is split into phases, each with its own exit code. A server accepts nothing until every phase is up.
- CI builds and tests on Windows, Linux and macOS.
- The CMake build and the hand-maintained Visual Studio solution are kept in step by a test (`check_vs_sync`).

Performance
---

1000 sessions, every session in one room. Each chat line goes to all 1000, so the offered load is 1000² messages per
interval. Linux, Release build, 5 shard threads: 4 in `GatewayServer`, 1 in `ChatServer`. Each process also has a link
thread and a ZeroMQ I/O thread.

| Offered msg/s | Client processes | Delivered msg/s | Latency p50 | Latency p99 | Sessions still connected |
|---|---|---|---|---|---|
| 500k | 8 | 463,188 | 0.5 ms | 3.2 ms | 1000 |
| 1M | 8 | 948,281 | 1.2 ms | 6.3 ms | 1000 |
| 2M | 8 | 1,912,900 | 1.6 ms | 5.0 ms | 1000 |
| 4M | 8 | 3,839,640 | 6.0 ms | 130 ms | 1000 |
| 6M | 20 | 5,466,309 | 4.5 ms | 21.6 ms | 1000 |
| 8M | 20 | 7,177,880 | 82 ms | 1,077 ms | 1000, but 431 in one of 3 runs |

![Delivered vs offered load at 1000 sessions](docs/benchmark-1000-sessions.svg)

- Median of 3 runs. Measured on one machine over loopback: Intel i9-13900HX laptop, Ubuntu 22.04 on WSL2.
- Up to 6M the servers keep every session. Delivered is below offered because the time to connect and log in counts.
- Under the same load the single server of `v1.1.0` (`NetworkServer`, 4 threads) has the same median up to 6M. At 4M one
  of the pair's 3 runs delivered 2.6 % less.
- The pair uses 1.2 times the CPU of the single server at 500k and from 4M, and about the same at 1M and 2M.
- Latency varies between runs at 2M and 4M: one of 3 runs had a p99 of 1.1 s at each. The single server's did not.
- At 8M each server lost sessions in one of 3 runs.
- `v1.1.0` was also compared with servers written in Rust, Go, asio's example style and Node.js
  ([comparison](docs/benchmark.md#comparison-with-other-implementations)).

Ranges, CPU, method and earlier results: [`docs/benchmark.md`](docs/benchmark.md).

Components
---

| Name | What it is |
|---|---|
| `ProtoLib` | `.proto` files and generated code |
| `ChatLib` | The chat service: login, rooms, chat |
| `ChatServer` | Its server executable |
| `NetworkClient` | Interactive console client |
| `DummyClient` | Load-test client |
| `GatewayServer` | Client-facing server executable, from wirecore |
| `tests` | `wire_test`, `dummy_client_test`, `chat_test`, `load_test`, `contract_gateway_test` |
| `bench` | The same chat server in asio, Go, Rust and Node.js, for comparison |

The single-process server of earlier versions, `NetworkServer`, is in the tag `v1.1.0`.

Build
---

```
git submodule update --init --recursive
cmake --preset windows-msvc    # or linux / macos
cmake --build --preset windows-msvc
ctest --preset windows-msvc
```

- On Windows the Ninja preset needs a Visual Studio developer command prompt.
- The first build compiles protobuf and libzmq from source and takes a few extra minutes.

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

From the repository root, each server in its own terminal:

```
ChatServer    --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer/chat_config.example.json
GatewayServer --ip 127.0.0.1 --sid 0.0.2.1  --config ChatServer/gateway_config.example.json
NetworkClient 127.0.0.1 10000 <name>
DummyClient --ip 127.0.0.1 --port 10000 --session 100 --duration 10
```

The executables are in `build/<preset>/bin/`. Ctrl+C stops a server. In `NetworkClient`, `/join <room>` enters a room, a
line is a chat message, and `quit` exits.

A server's command line names the instance (`--ip`, `--sid`) and its environment file (`--config`); everything else is
in the file. The clients accept `--log-level <level>` and `--log-dir <folder>` (no file log by default).

Status and limitations
---

This is a personal project. It is not ready for production use.

- No authentication and no encryption. A login is only a name.
- The link between the two servers has no encryption or authentication either. Keep `ChatServer` on a private address.
- One `ChatServer` holds all rooms. The gateway can use several backends, but rooms are not shared between them.
- A room is only a member set: no member list, owner, password or history. A session is in one room at a time.

Planned: a Godot client.

Documents
---

| Document | Contents |
|---|---|
| `docs/architecture.md` | The two processes, projects, sessions, rooms and ordering, clients, tests |
| `docs/build.md` | Building on each OS (CMake, Visual Studio solution, protobuf), running the executables |
| `docs/startup.md` | How the two servers start, fail and stop, as sequence diagrams, with real logs |
| `docs/protocol.md` | Chat messages, replies, error codes, flow, byte examples |
| `docs/benchmark.md` | Load measurements, how to run them, and what they do and do not show |
| `docs/specs/2026-09-17-asio-cmake-migration-design.md` | asio/CMake migration design and the alternatives considered |
| [wirecore's documents](https://github.com/ewanshin/wirecore/tree/master/docs) | The frame format, the gateway, the link and the backend framework |

Every document has a Korean mirror next to it (`*.ko.md`). Code comments are English followed by Korean.

Dependencies
---

| Library | Version | License | How |
|---|---|---|---|
| wirecore | submodule commit | MIT | git submodule; the libraries below are its submodules |
| asio (standalone) | 1.38.2 | BSL-1.0 | git submodule, header-only |
| protobuf | 3.21.12 | BSD-3-Clause | git submodule, built from source |
| spdlog | 1.17.0 | MIT | git submodule, header-only |
| libzmq | 4.3.5 | MPL-2.0 | git submodule, built from source |

Origin and license
---

- 2020: a reduced rewrite of zeliard/EasyGameServer (MIT), using WinSock2 overlapped I/O and APC.
- 2026: the server was rewritten from scratch on asio and CMake. The load-test client's behaviour is inherited
  from the 2020 version.

MIT License. See `LICENSE`. The EasyGameServer notice is in `NOTICE`.
