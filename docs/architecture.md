# Architecture

English | [한국어](architecture.ko.md)

What the code is and how it runs: the folders and build targets, each project, the wire protocol summary,
the thread model, the session and server lifecycles, and what the tests check. The protocol itself is
specified in `docs/protocol.md`; how to build and run is in `docs/build.md`.

## Current state

Latest tag `v1.0.0` (2026-12-22).

- `v0.2.0` (2026-09-19): asio + CMake migration, LPN framing + protobuf protocol.
- `v0.3.0` (2026-09-22): the duplicate length field was removed and `type_` was flattened to one operation per value (wire change).
- `v1.0.0` (2026-12-22, no wire change):
  - Start-up split into `pre_init_instance`/`init_instance`/`start`, with exit codes 1/2/3.
  - The server's command line holds only `--ip`, `--sid` and `--config`; everything else is in the environment file.
  - Listening (bind/listen) is separate from serving (accept and packet handling).
  - `.clang-format` added.
  - A failed accept is retried after 100 ms.
- Verified platforms:
  - Windows: MSVC. Both CMake and the VS solution.
  - Linux: WSL2 Ubuntu 22.04, g++ 11.4, CMake 3.22.
  - macOS: 27.0 arm64, Apple clang 21, CMake 3.31.
- Build and tests were verified on all three after these changes: Windows and Linux 2026-10-02, macOS 2026-10-06.
  - Ctrl+C/SIGINT stops the server cleanly on Windows and Linux.
  - macOS returned exit codes 1 (bad config), 0 (clean stop) and 2 (busy port).
- `v1.0.0` (2026-12-22):
  - GitHub Actions passed on all three.
  - Locally on Windows: CMake and the VS solution, `smoke_test` 20 times in a row, `DummyClient` with 100 sessions.
  - The failed-accept path was checked on Windows only, by injecting the error in a temporary build: the server
    accepted again after 5 failures, and `stop()` returned while accepts kept failing.
- `listen_config.backlog` and `max_sessions` (2026-12-23): all four tests passed on
  - Windows: CMake, and the VS solution in Debug and Release.
  - Linux (WSL2): also with `ulimit -n 256`.
  - macOS: with the stock limits (`kern.ipc.somaxconn` 128, `ulimit -n` 256), and `smoke_test` 20 times in a row.
- Chat rooms and the room list (2026-12-25, new messages, no change to existing bytes): verified on Windows, Linux
  and macOS.
  - Windows: CMake and the VS solution in Debug and Release, 0 warnings, all four tests. `smoke_test` 50 times in a
    row on CMake Debug and VS Release. `NetworkClient` `/rooms`, `/join`, `/leave` and `DummyClient` with 100 sessions
    in 5 rooms.
  - Linux (WSL2): `linux` and `linux-release`, all four tests. `smoke_test` 50 times (Release) and 20 times (Debug).
  - macOS: `macos` and `macos-release`, 0 warnings, all four tests. `smoke_test` 20 times (Release) and 10 times
    (Debug). `DummyClient` with 200 sessions in 5 rooms, all connected. `NetworkClient` `/join`, `/rooms`, `/leave`.
- Stage 2a (2026-12-27): `ChatServer` runs the LOBBY service on wirecore's backend behind `GatewayServer`.
  `contract_single_test` and `contract_gateway_test` run one LOBBY contract against both servers. Measured on WSL2
  (`docs/benchmark.md`).
- After the wire change (Windows and Linux 2026-09-20, macOS 2026-09-22) each OS also ran:
  - `smoke_test` 20 times in a row.
  - `DummyClient` with 100 sessions.
  - A Windows `NetworkClient` and `DummyClient` against that OS's server, with Korean names and chat.
- GitHub Actions builds and tests all three on every push to the public `master` that changes more than documents
  (since 2026-12-09).
- Planned clients: pure C++ (present), Godot, maybe Unity. No Godot/cocos2d-x client yet.

## Overview

A TCP chat server and two clients on standalone asio 1.38.2 + C++20 coroutines.
The protocol is LPN framing with a protobuf body (`docs/protocol.md`).
Log strings inside the sources are English.

There are 15 projects (build targets) of strandwire. Other folders and files:

- `common/lpn/` - the wire protocol implementation. Header-only, so no project of its own.
  CMake: INTERFACE target `netsys_common`. VS: the `common\lpn` filter of `ServerLib`.
- The other headers in `common/`:
  - `server_define.h` - constants unrelated to the wire (`LISTEN_PORT`, `INVALID_ID`).
  - `utf8.h` - strict UTF-8 validation.
  - `error_text.h` - locale-independent English descriptions of `std::error_code`.
  - `console.h` - console UTF-8 I/O helpers and the ESC key watcher. Included only from `main.cpp` files.
  - `os_limits.h` - limits the OS puts on the server (the listen queue cap). Its platform branches are the only
    ones outside `console.h`.
- `strandwire.sln`, `strandwire.props`, `strandwire.config.props` - the hand-maintained VS solution and its
  shared property sheets.
- `tools/publish_public.sh` - builds the `public-en` branch for the public repository.
- `tools/bench.sh` - runs `NetworkServer` and `DummyClient` for every threads × sessions × client processes
  combination and prints a Markdown table (`docs/benchmark.md`).
- `tools/bench_gateway.sh` - the same for `GatewayServer` with its backend, `EchoServer` or `ChatServer`.
- `.github/workflows/ci.yml` - GitHub Actions build and test on three OSes (`docs/build.md`, "GitHub Actions").
- `third_party/wirecore` - the one git submodule. It holds the shared server code and the third-party
  libraries. The install scripts for the VS solution are in its `tools/`.
  - `third_party/asio` - headers in `include/`.
  - `third_party/protobuf` - tag `v3.21.12`.
  - `third_party/spdlog` - tag `v1.17.0`, used header-only.
  - `third_party/libzmq` - tag `v4.3.5`.
- `docs/protocol.md` - **the reference for the protocol.** Byte layout, constants, messages and msgids, error codes,
  flow, byte examples, a checklist for clients in other languages (sections 1-12), design decisions and the change
  guide (sections 13-16). `test_documented_examples` in `wire_test` checks the examples against the implementation.
  When the protocol changes, update this document and that test together.
- `docs/specs/2026-09-17-asio-cmake-migration-design.md` - asio/CMake migration decisions, alternatives considered
  (appendix A). Its section 5 (the old struct protocol) is superseded by `docs/protocol.md`. How protobuf is built is
  in `docs/build.md`.

## Projects

One folder = one CMake target = one vcxproj, all with the same name. The exception is `tests/` (seven executables).

| Project | Kind | Folder | Depends on | Summary |
|---|---|---|---|---|
| `LogLib` | static lib | `LogLib/` | spdlog | Wrapper around spdlog's asynchronous logger |
| `ProtoLib` | static lib | `ProtoLib/` | protobuf | `.proto` files and generated code |
| `ServerLib` | static lib | `ServerLib/` | common, ProtoLib, LogLib | All logic of the single server |
| `ChatLib` | static lib | `ChatLib/` | ProtoLib, wirecore (backend) | The LOBBY service of `ChatServer` |
| `ChatServer` | executable | `ChatServer/` | ChatLib, wirecore (common) | LOBBY backend behind `GatewayServer` |
| `NetworkServer` | executable | `NetworkServer/` | ServerLib | Thin server executable |
| `NetworkClient` | executable | `NetworkClient/` | ProtoLib, wirecore (common, lpn, logging) | Interactive console chat client |
| `DummyClient` | executable | `DummyClient/` | ProtoLib, wirecore (common, lpn, logging) | Load-test client |
| `wire_test` | test | `tests/` | common, ProtoLib | Byte-level wire format test |
| `smoke_test` | test | `tests/` | ServerLib | In-process end-to-end server test |
| `app_test` | test | `tests/` | ServerLib | Config loading and start-up phases |
| `dummy_client_test` | test | `tests/` | wirecore (common, lpn, testing) | DummyClient options, echo payload, rooms |
| `chat_test` | test | `tests/` | ChatLib, wirecore (gateway, testing) | `ChatLib` behind a gateway, in one process |
| `load_test` | test | `tests/` | ChatLib, wirecore (gateway, testing) | The same pair under load and abuse: a client that does not read, 40 chatting at once, a close during a write, random frames, the limits |
| `contract_single_test` | test | `tests/` | ServerLib, wirecore (lpn, testing) | LOBBY contract on the single server |
| `contract_gateway_test` | test | `tests/` | ChatLib, wirecore (gateway, testing) | LOBBY contract on gateway + `ChatServer` |

### LogLib

`nslog::logger`, a wrapper around spdlog's asynchronous logger.

- Pattern `[date time.ms][module][level][thread]message`, levels trace..fatal.
- Arguments are streamed, no format string: `server_log.info("[session ", id, "] closed: ", why)`.
- The file log is **optional and off by default.** No file when `configuration::folder_name` is empty.
  `--log-dir <folder>` on a client, `log_config.dir` in the server's environment file, turns on a daily file.
- Only `logger.cpp` includes spdlog. Projects that log pay neither spdlog's include path nor its compile time.
- Uses its own thread pool instead of the global registry.
- On Windows it writes to the console with `WriteConsoleW`, so UTF-8 names display regardless of the code page.
  The option macros are at the top of `logger.cpp`.

Access goes through one singleton macro per module:
`server_log` in `ServerLib/server_log.h`, `client_log` in each client folder's `client_log.h`.

**Lifetime rules:**

- `main()` calls `start({level, module name, folder})` and calls `stop()` before it returns.
  During static destruction spdlog's internal statics may already be gone.
- Logging before `start()` or after `stop()` is silently dropped.
- Call `start`/`stop` only before worker threads start and after they are joined.

### ProtoLib

Static library of the `.proto` files (`chat.proto`, `error_code.proto`, `lobby_config.proto`, `chat_config.proto`) and the
protoc-generated code.

- Generated code is not committed. CMake puts it in `<build>/ProtoLib/gen`, VS in `build\vs\gen`.
- Consumers write `#include "chat.pb.h"`.
- Package and message names determine the msgid. **Renaming changes the wire contract.**
- `.proto` conventions (`docs/protocol.md` section 8):
  - proto2, lower snake_case, suffixes `_req`/`_res`/`_noti`.
  - The first field of a response is `required int32 error_code_ = 1`.
  - Error codes come in ranges of 100 per domain (1-99 system, 100- auth, 200- lobby ...).
- When adding a `.proto`, also update `NETSYS_PROTO_FILES` in `ProtoLib/CMakeLists.txt`,
  `CustomBuild`/`ClCompile` in `ProtoLib.vcxproj`, and `.filters`.

### ServerLib

All server logic. Server features are almost always changed here. Details in "Architecture".

- `server_app` - the process as phases: config -> logger -> connections -> assets -> listen -> serve; reverse teardown.
- `server_config` - configuration: identity from the command line, environment from the JSON file, validation,
  `describe()`.
- `server` - acceptor, worker threads, start/stop, `server_options`.
- `shard` - one worker thread's `io_context` and the sessions on it: the rooms it owns, room members living on it,
  write flush.
- `session` - one connection: receive coroutine, send queue and writes, tunnel table, timeout watchdog.
- `session_manager` - the shards, room join/leave/send, session count, id allocation.
- `lobby_service` - message handlers of the LOBBY tunnel.

It is a library so that `smoke_test` can run the server in the same process. Consumers: `NetworkServer` and `smoke_test`.

### NetworkServer

The server executable. Only `main.cpp`, which wires the console (UTF-8 output, ESC watcher) to `server_app`.
Everything between process start and "server ready" is in `ServerLib/server_app.h`.

**Start-up phases**, in order, grouped into the lifecycle methods of `server_app`. The first failure stops
the sequence and tears down only the phases that came up, in reverse. Nothing is accepted before every phase is up.
Sequence diagrams of start, failure and stop: `docs/startup.md`.

| Method | # | Phase | What | Failure |
|---|---|---|---|---|
| `pre_init_instance` | 1 | config | Take the config `main()` loaded with `load_config` (identity from the command line, environment from the `--config` file, validated) and print it | returns false |
| | 2 | logger | `server_log.start()` with the loaded log config. From here on every phase can log | Message on stderr, returns false |
| `init_instance` | 3 | connections | `server_component`s added with `add_connection()` (DB, cache, discovery). Empty today | Components that came up are torn down |
| | 4 | assets | `server_component`s added with `add_asset()` (data loaded before serving). Empty today | Same |
| | 5 | listen | Construct `server`, register handlers, bind/listen. The OS completes handshakes from here; nothing is accepted or read | Fatal log, returns false |
| `start` | 6 | serve | (Later: connect to other servers.) Accept loop and worker threads; packets are handled from here | Fatal log, returns false |

`stop()` requests a stop, `wait()` blocks until the server stopped, and `exit_instance()` runs the same list
backwards: serve -> listen -> assets -> connections -> logger. `server_app::trace()` records `up:`/`fail:`/`down:`
entries for tests. `listening()` is true from phase 5, `serving()` from phase 6.

The rule behind the split: **until `start()` a client can connect, but no packet is handled.** The bytes it
sends wait in the kernel and are read once the serve phase is up (`test_listen_before_start` in `smoke_test`).

**Everything from the logger's start to `server ready` is in the log.** Each phase logs `phase 'X' up (N ms)` and
each lifecycle method logs `<method> success` when it returns true (`start success: server ready` last);
a failure logs the phase's own reason, then one fatal line `<method> failed at phase 'X' after N ms: start-up
aborted, tearing down`, before the teardown takes the logger down. `server stopped` is logged when the serve
phase goes down, so it never appears for a start-up that failed.

`main()` loads the config itself (`load_config`, a `config_error` prints the message and usage on
stderr), then calls `pre_init_instance`, `init_instance` and `start` as three separate statements. Each failure
prints one line to stderr and exits with its own code, so a script or a service manager can tell them apart:

| Exit code | Step | Meaning |
|---|---|---|
| 0 | - | Clean stop |
| 1 | `load_config`, `pre_init_instance` | Invalid config, or the logger did not start |
| 2 | `init_instance` | A connection, an asset or the listen socket did not come up |
| 3 | `start` | Could not start serving |

Codes are small positive numbers. An exit status is 8 bits on POSIX and an unsigned 32-bit value on Windows, so
a negative code shows up as 255 or 4294967295.

**Console lines outside the logger's lifetime.** The logger exists only between phase 2's up and down. The lines
before it (config, phase 'config' up) and after it (phases 'logger' and 'config' down, `exited with code 0`) go
to stdout, errors to stderr, each prefixed `[NetworkServer]`. `note()`/`note_error()` in `server_app.cpp` pick the
logger when `server_log.running()` and the console otherwise. This is the one allowed console output in
`ServerLib`.

**Configuration** (`ServerLib/server_config.h`). The command line says who this instance is and where its
environment file is. The file holds everything else. The two never overlap, so there is no precedence.

Command line (`parse_command_line`):

| Option | Default | Valid |
|---|---|---|
| `--ip <address>` | `0.0.0.0` (every interface) | IPv4 or IPv6 address to listen on |
| `--sid d.i.t.id` | `0.0.11.1` | `domain.idc.type.id` |
| `--config <file>` | none (all defaults) | JSON parsed with protobuf `JsonStringToMessage`; unknown keys are errors |

Environment file (schema `ProtoLib/lobby_config.proto`, package `config`). The root message `lobby_config` has
one section per concern, so the JSON reads `{ "log_config": {...}, "listen_config": {...}, "room_config": {...} }`:

| Key | Default | Valid |
|---|---|---|
| `listen_config.port` | 10000 | 0..65535 (0 = ephemeral, tests) |
| `listen_config.threads` | number of CPU cores | 1..1024 |
| `listen_config.session_timeout_ms` | 5000 | >= 1 |
| `listen_config.backlog` | 1024 | 1..65535; above the OS limit the server refuses to start (exit code 2) |
| `listen_config.max_sessions` | 1000 | 1..1000000; above `ulimit -n` minus 64 the server refuses to start (exit code 2) |
| `room_config.max_members` | 300 | 1..65535; a join above it gets `ROOM_FULL` |
| `log_config.level` | info | trace..fatal, off |
| `log_config.dir` | none (file log off) | folder |
| `log_config.console` | true | `false` turns the console sink off (tests, services) |

- An absent option or key keeps the default (proto2 `has_*`).
- Every invalid value is reported at once, from both halves.
- **One schema file per server: `<server>_config.proto`.** This server is LOBBY, hence `lobby_config.proto`.
  Sections every server shares (`log_config`, `listen_config`) move to a `base_config.proto` (name not final)
  that the server files `import` when the second server appears. Server-only sections are added to the root
  message as they come; today LOBBY has none.
- `NetworkServer/lobby_config.example.json` is the template; `NetworkServer/lobby_config.json` is gitignored
  for local copies.
- **There are three ways to stop cleanly and all of them converge on `server::stop()`.**
  - ESC on the console. `console::key_watcher`. Active only when stdin is an interactive console.
  - Ctrl+C, SIGTERM. Received by the library's `signal_set`.

### NetworkClient

The console chat client for humans. Used to check server features by hand.
Usage: `NetworkClient <host> <port> <name>`.

- On connect it opens the LOBBY tunnel by anycast, receives the server's sid, and logs in automatically.
- One input line = one chat message, sent to the current room. `/join <room>` enters a room, `/leave` leaves it.
- `/rooms` lists the rooms on one line: `ROOMS [7: 2/300] [8: 1/300]`, or `ROOMS none`.
  `quit` exits.
- Join and leave results and the room's member notices are log lines. Chat outside a room logs
  `CHAT FAILED [NOT_IN_ROOM]`.
- Sends a NOOP heartbeat every 3 seconds.
- The `io_context` runs on a background thread; the main thread only reads stdin. Input is handed to the io
  thread with `asio::post`, keeping socket access single-threaded.
- Input before the login response prints "not logged in yet" and is dropped.

### DummyClient

The load-test client. The automated tests do not cover concurrency or broadcast load; after changing the
server's threading or send path, verify with this.

- N sessions on a single-threaded `io_context`.
- Per session: open the tunnel → log in as `UserName<n>` → random delay of 0..interval-1 ms → repeat:
  1. Join a random room of 1..`--rooms`, not the previous one. `ROOM_FULL`: wait one interval and pick another.
  2. Chat `--chats-per-room` lines, one per interval.
  3. Wait one interval, so the last line's echo arrives, then leave.
- Heartbeats too.
- Each chat line ends with `#<seq>`. When the session receives its own line back (`chat_noti` with its name and a
  pending `<seq>`), the round trip is one latency sample. The wire does not change.
- Options: `--ip --port --session --duration --interval-ms` (default 1000) `--first-index` (default 1001)
  `--rooms` (default 10) `--chats-per-room` (default 10) `--room-size` (default 0) `--mode chat|echo|idle`
  (default chat) `--window` (default 1) `--payload-bytes` (default 32) `--bind-ip` `--log-level` `--log-dir`.
- `--room-size N` with N > 0: each session joins room `(<n> - first-index) / N + 1` once and keeps chatting there.
  `--rooms` and `--chats-per-room` are ignored.
- `--mode echo` sends stamped DATA instead of chat and `--mode idle` only heartbeats. They need a server that
  echoes DATA, such as wirecore's `EchoServer` behind `GatewayServer` (`tools/bench_gateway.sh`).
- `--rooms 0` chats without joining, for the servers under `bench/`, which have no rooms. NetworkServer answers
  it with `NOT_IN_ROOM`. `--chats-per-room 0` never leaves the first room.
- `--first-index` is the first `<n>` of `UserName<n>`. Several processes against one server need disjoint ranges.
- `--duration` (seconds) 0 runs forever. Otherwise it prints one statistics line after that time and exits:
  `sessions logged_in connected chats_received throughput_msg_per_s latency_p50_ms latency_p99_ms latency_samples
  rooms_joined room_full member_notis` (`key=value`, parsed by `tools/bench.sh`).
  - `room_full` counts joins answered `ROOM_FULL`; `member_notis` counts `room_member_noti` received.
  - `connected` counts sessions still open at the end. Fewer than `logged_in` means the server closed some.
  - `throughput_msg_per_s` is `chats_received` over the whole run, including the connect and login ramp.
  - Latency percentiles are nearest-rank over all samples; 0 when there are none.
- Exit code 0 when every session logged in. Usable as a pass/fail check in scripts.
- One process is a single thread with synchronous writes. Above about 100k received messages per second it can
  become the bottleneck before the server; split the load with `tools/bench.sh --clients` (`docs/benchmark.md`).

### wire_test

Unit test that runs without a server. **Its expected byte strings are the wire contract.**
Run it first after touching `common/lpn/`. Change the expected values only when the wire is changed on purpose.
No framework, just a `CHECK` macro (prints the location and exits with code 1 on failure).

Checks:

- Big-endian helpers.
- sid assembly/decomposition/text/parsing.
- Three published FNV-1a 32-bit test vectors.
- Full byte strings of three golden packets: NOOP heartbeat, LOBBY anycast CONNECT, DATA carrying `chat.login_req`.
- The 16 byte examples of `docs/protocol.md` section 11 and the 12 msgid values of section 8 (`test_documented_examples`).
- Decode rejection: short tunnel packet, tunnel id ≥ 32, shorter than the header.
- `read_frame` rejecting an oversized frame.
- Loopback round trip.
- The five dispatcher results and the duplicate-registration exception.
- Fuzzing (`test_fuzz`), fixed seed so every platform runs the same inputs:
  - `decode_body` on 20,000 random bodies: each ends in a frame or `protocol_error`; a decoded frame encodes back to
    the same bytes.
  - `dispatch` on 20,000 mutated messages and noise: each ends in a `dispatch_result`, and all five occur.
- `utf8::is_valid`: UTF-8 Korean and 4-byte characters pass; CP949 bytes, truncated sequences, overlong forms and surrogates fail.

### smoke_test

End-to-end test that starts a real server and connects over real TCP sockets. Run it first after changing server logic.

- Links `ServerLib` and starts the server in the same process on port 0 (ephemeral).
- Runs the scenario coroutines on a separate `io_context` on the main thread.
- The only direct question to the server is `session_count()`. Everything else goes through the socket.
- `main()` starts `server_log` console-only, so a failed run shows what the server saw.
- Set it as the start-up project in VS and press F5 to debug the server code in one process.

`test_main_flow`:

- DATA on a closed tunnel → FAILED.
- CONNECT to an unserved tunnel (REGION) → FAILED.
- LOBBY anycast CONNECT → accepted with sid `0.0.11.1`.
- Chat before login → `chat_res{NOT_LOGGED_IN}`.
- Empty name → `INVALID_NAME`.
- Two clients log in with different ids.
- Duplicate login → `ALREADY_LOGGED_IN`.
- Chat outside a room → `chat_res{NOT_IN_ROOM}`.
- Both join room 1; the first gets `room_member_noti` for the second.
- Chat → the sender gets `chat_res` then `chat_noti`, the other client gets `chat_noti`.
- UTF-8 Korean chat reaches the room unchanged.
- CP949 bytes are rejected with `INVALID_TEXT` and not sent to the room.
  The one `invalid UTF-8` line protobuf prints here is expected.
- NOOP/PING heartbeat replies.
- Unknown msgid and unknown packet type (`type_` 0x7F) keep the connection up.
- DATA after DISCONNECT → FAILED.
- Malformed frame (a CONNECT too short to hold the sid) → connection closed.
- Closing the socket → session count drops.

`test_rooms`: 4 threads, a cap of 3, five clients. Rooms 7 and 8 have different owner shards.

- Before login: `join_room_req`, `leave_room_req` and `room_list_req` → `NOT_LOGGED_IN`.
- After login, with no rooms yet: an empty list and `max_members` 3.
- `room_id` 0 and -5 → `INVALID_ROOM`. Leave and chat outside a room → `NOT_IN_ROOM`. A second join → `ALREADY_IN_ROOM`.
- Three join room 7 with counts 1, 2, 3; each earlier member gets `room_member_noti`. The fourth → `ROOM_FULL`.
- A chat in room 7 reaches its three members and nobody in room 8, and the other way round.
- The room list gathers both owner shards: `7:3 8:2`, in that order. Room 8 leaves the list with its last member.
- `leave_room_req`: the others get `room_member_noti{joined=false}`; chat then reaches the rest only.
- A closed connection leaves its room and frees its place. A room emptied and joined again counts 1.
- DISCONNECT of the LOBBY tunnel leaves the room.

`test_close_during_write`: regression test. Provokes the race between the server closing a session and a
reply still in flight, 100 times. See the send-queue rule in "Session lifecycle".

`test_timeout`: a server with a 300 ms timeout. The connection survives while heartbeats flow and is dropped when they stop.

`test_listen_before_start`: after `init_instance()` only, a client connects and sends a heartbeat; 300 ms later the
session count is still 0. After `start()` the queued connection is accepted and the heartbeat answered.

`test_send_queue_overflow`: a client that stops reading (4 KiB receive buffer) is closed with `send queue overflow`
after 40-90 lines of 32 KiB, depending on the OS's socket buffers. The sender keeps at most 8 lines unanswered,
stays connected and gets every `chat_res`. Both are in room 1.

`test_broadcast_load`: 4 threads, 40 clients in room 1 send 25 lines each at once. Every client receives all 1000
`chat_noti`, each sender's lines in order. It found both send-queue fixes in "Session lifecycle": the write at a full
queue (24 of 50 Linux Release runs failed without it) and the byte limit (9 of 50 Windows Debug runs).

`test_fuzz_frames`: 150 connections send 1-12 random frames each (fixed seed), mostly well-framed with a defined
type, a tunnel id near 32 and a known msgid, sometimes raw noise, then a heartbeat. Each connection is answered or
closed. Afterwards a clean client logs in, joins a room and chats. protobuf logging is silenced meanwhile.

### app_test

Tests for `server_config` and `server_app`. No sockets except an ephemeral listen; the logger runs with level off.

- Defaults; identity from the command line and environment from the file; unknown keys (including `sid` in the
  file), bad values, missing values, unknown options (including `--port`) and broken JSON rejected with the value
  named; all problems from both halves reported together.
- Full lifecycle trace: `up:` config, logger, connection, connections, asset, assets, listen, serve, then `down:`
  in reverse. `listening()` without `serving()` between `init_instance` and `start`.
- A failing connection or asset: later phases never run, the components that came up are shut down in reverse,
  the app is not listening. A logger that cannot start (log folder under a regular file) fails `pre_init_instance`.
  A config loaded from a command line reaches the app unchanged.

Hang protection:

- Session-count checks poll every 10 ms for at most 5 s.
- Client event loops are bounded with `run_for`.
- CTest timeout 60 s.

Not covered: sustained load (→ `DummyClient`), a failed accept.

Note: session-count polling sleeps the thread inside a coroutine, which stalls the client event loop meanwhile.
Cases that must keep receiving while waiting use the timer-based `sleep_for` coroutine.

## Two processes: gateway + ChatServer

The same chat service as `NetworkServer`, on wirecore's core. A client sees no difference.

```
client -- TCP, LPN --> GatewayServer -- ZeroMQ link --> ChatServer
```

| Process | From | Does |
|---|---|---|
| `GatewayServer` | wirecore | Client connections, framing, heartbeats, send queue limit. Forwards tunnel DATA over the link |
| `ChatServer` | `ChatServer/`, `ChatLib/` | Login, chat, rooms, room list (`docs/protocol.md` section 8). Listens on `bind_port` |

```
ChatServer    --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer/chat_config.example.json
GatewayServer --ip 127.0.0.1 --sid 0.0.2.1  --config <gateway config file>
```

- The gateway config names the backend: `"backends":[{"sid":"0.0.11.1","endpoint":"tcp://127.0.0.1:19200"}]`.
- The gateway's keys and the link are described in wirecore's `docs/architecture.md`.

| `chat_config` key | Meaning | Default |
|---|---|---|
| `log`, `link`, `session_timeout_ms`, `threads` | As for wirecore's `EchoServer` | wirecore's |
| `bind_port` | Port of the link, required | - |
| `room.max_members` | Room size limit, 1..65535 | 300 |
| `linger_ms` | How long a session stays after its tunnel closes. 0 is off | 30000 |

Sessions and rooms:

- A session is one LOBBY tunnel: (gateway sid, tunnel, ctx). ctx names the client connection on its gateway.
- A session lives on one shard of `ChatServer`, picked by a hash of that key.
- A room is owned by shard `room_id % threads`. The owner alone keeps the member list, so joins, leaves and lines are
  ordered there. The other shards keep only their own members.
- A line goes from the owner with one post to each shard that has members. Each of those shards sends one MULTICAST
  record per gateway with members, the ctxs ascending.
- So one line costs at most shards × gateways records, whatever the member count.

Ordering: **every record to one session is sent by that session's shard.** So, as on the single server:

- `chat_res` arrives before the sender's own `chat_noti`.
- No room message arrives before `join_room_res` or after `leave_room_res`.
- Every member sees a room's messages in the same order.

Linger:

- DISCONNECT of the LOBBY tunnel detaches the session. It leaves its room at once, and the other members get
  `room_member_noti{joined=false}`.
- A CONNECT on the same connection within `linger_ms` reattaches it: still logged in, in no room.
- When the time ends, the session closes and the login is gone.
- A new connection is a new ctx, so a new session.

Link overload limit:

- Each side queues at most `link.sndhwm` messages for the other (default 10000), each up to 256 KiB: about 2.5 GiB.
- A send past that is refused, and the sender declares the other side dead. It logs `send refused`.
- When the gateway falls that far behind, `ChatServer` drops every session of that gateway. The gateway then sees
  silence and closes their LOBBY tunnels.
- Batches the shards hand over for a dead peer are counted in `dropped_batches` of the link stats line.
- The single server closes only the client that reads too slowly. The gateway does that too, by its send queue limit.

## Origin

- A reduced rewrite of zeliard/EasyGameServer (MIT, 2013). Its notice is in `NOTICE`.
- 2020, first version: WinSock2 overlapped I/O + APC server.
- 2026-09-17: complete rewrite on asio + CMake.
- 2026-09-19: the struct-memcpy protocol replaced by LPN framing + protobuf.
- 2026-09-20: duplicate length field removed, `type_` flattened to one operation per value.
- DummyClient's behaviour (chat every second after login, `UserName<n>` names) comes from EasyGameServer.

## Design

### Wire protocol (`common/lpn/`)

The protocol is specified once, in `docs/protocol.md`: packet layout (section 3), the `type_` and heartbeat
constants (4), tunnel packet behaviour (5), the server sid (6), msgid (7), the LOBBY messages with their
fields, server handling and msgid values (8), error codes (9), the flow (10) and byte examples (11). This
section only states what the server code relies on.

- Every multi-byte integer is **big-endian** and assembled byte by byte. No struct memcpy.
- A packet is `[frame_len][type_][param_]` followed, for tunnel packets (`type_` 1-5), by `server_sid` and,
  for DATA, by `msgid` and the protobuf body. A heartbeat (`type_` 6) is 6 bytes.
  In code: `lpn::is_tunnel_packet(type)` / `frame::is_tunnel()`.
- A tunnel id ≥ 32 makes the decoder throw `protocol_error`, because the session indexes its tunnel table with it.
- **Tunnel id (`param_` of a tunnel packet, 0-31) = server type**: 2 GWS, 4 AUTH, 9 QUEST, 10 ITEM, 11 LOBBY,
  13 REGION, 14 AI. This server serves LOBBY only.
- **`server_sid`**: 4 × 16 bits, text form `domain.idc.type.id`. `type` equals the tunnel id. `id` 0 is anycast.
  Server default `0.0.11.1`.
- **msgid**: `fnv1a32` of the full name including the package, e.g. `"chat.login_req"`. Stock protoc; the name
  reported by the runtime is hashed at registration time, so there is no hand-maintained id table and a renamed
  message shows up immediately as "unknown msgid".
- **Flow**: TCP connect → CONNECT (LOBBY, anycast `0.0.11.0`) → server's CONNECT (`0.0.11.1`) →
  `login_req`/`login_res` → `join_room_req`/`join_room_res` → `chat_req` → `chat_res` + `chat_noti` to the room.
  The client sends NOOPREQ every 3 seconds.
  The server drops a connection after 5 seconds without any packet.

**All strings are UTF-8.** That is the rule for protobuf `string` fields.

- Under proto2, protobuf only logs an error and lets bad strings through, so the server validates with
  `utf8::is_valid` and rejects.
- The Windows console delivers input in the active code page (CP949 on Korean systems). `NetworkClient`
  converts with these helpers:
  - `console::read_line` - `ReadConsoleW` → UTF-8 on a console, pass-through on a pipe.
  - `console::arg_to_utf8` - command-line arguments.
  - `console::init_utf8_output` - switches the console output code page to UTF-8 and restores it at exit.
- Switching the console **input** code page to UTF-8 is not used: older conhost delivers Korean as NUL.
- A new executable that handles human input or names uses the same helpers.

Wire constants live only in `common/lpn/wire.h` and the byte layout only in `common/lpn/frame.h`. How to change
the wire or add a message is in "Change procedures" below.

### Files in `common/lpn/`

| File | Responsibility |
|---|---|
| `wire.h` | Every wire constant, heartbeat period and timeout, `MAX_FRAME_SIZE` (1 MiB), big-endian `put_*`/`get_*` |
| `sid.h` | `lpn::sid` assembly/decomposition/text/parsing, anycast check |
| `frame.h` | `lpn::frame`, `make_tunnel`, `make_heartbeat`, `encode`, `decode_body`. Malformed frames throw `protocol_error` |
| `msgid.h` | `fnv1a32`, `msgid_of<M>()`, `encode_message` (msgid + body) |
| `frame_io.h` | asio coroutines `read_frame` (size check before allocation), `async_write_frame`, synchronous `write_frame`, `shared_buffer` |
| `dispatcher.h` | `message_dispatcher<Ctx>`. Registering one function pointer deduces the message type and msgid from its signature. Results: `ok`/`too_short`/`unknown_msgid`/`parse_error`/`not_initialized` |

Implementation rules independent of the wire are in `docs/protocol.md` section 14: enforcing the maximum size,
logging unknown msgids, answering DATA on a closed tunnel with FAILED, and so on.

### Server thread model

- `threads` (environment file) shards. A shard is one `io_context` run by exactly one worker thread, plus the
  sessions on it (`ServerLib/shard.h`).
- Each accepted socket goes to the next shard in turn and stays there. Session members are touched only on that
  shard's thread, so a session needs no strand and holds no lock.
- The shard's session map is touched only on its thread. The session count and the id counters are atomics.
  The server code holds no mutex; asio still locks internally for a post from another thread.
- Room delivery: one `asio::post` per shard with members, not per session. The shard then calls `send()` on each
  of its members that has the tunnel open. One encoded packet (`shared_buffer`) is shared by every recipient.
  Details in "Chat rooms".
- Anything that touches a session from another thread must post to its shard the same way.
- Cost: no work stealing. A busy shard cannot hand sessions to an idle thread, so a slow handler delays every
  session on its shard.

### Chat rooms (`session_manager`, `shard`)

The protocol side (messages, errors, guarantees) is in `docs/protocol.md` section 8.

- Each room is owned by one shard, `room_id % shards`. The owner alone keeps the member list and the member count
  per shard, so the cap check, joins, leaves and the room's packets are ordered in one place.
- Each shard keeps `room id → members living here`. Delivery to them is plain calls on that shard.
- Join: the session's shard marks it `joining` and posts to the owner. The owner checks the cap, adds the member and
  sends `room_member_noti` to the others. It then posts back; the session's shard adds the session to its local list
  and sends `join_room_res`. Room packets that the owner sends later arrive after that answer.
- Chat: the session's shard posts the encoded `chat_noti` to the owner. The owner sends it to its own members with
  plain calls and posts it once to each other shard that has members.
- Leave: the session's shard removes it from its local list first, so no later room packet reaches it, then posts to
  the owner. The owner removes it and sends `room_member_noti` to the rest.
- Room list: the session's shard posts to every shard. Each posts the (id, count) of the rooms it owns back to the
  session's shard. Only that shard touches the gather state, so it needs no lock and no atomic. The last answer
  sorts the list and sends `room_list_res`, unless the session closed or its LOBBY tunnel was disconnected in the
  meantime, even if the tunnel is open again.
- `close()` and DISCONNECT of the LOBBY tunnel leave the same way, a join in flight included: the leave follows the
  join to the owner. A join ticket makes the session drop the answer to an abandoned join, even after a reopen.
- Cost of one line: one post to the owner (none if it is the sender's shard), one post per other shard with members,
  one queue push per member. Encoded once.
- A room with members on every shard costs a post to every shard per line. Rooms of at most a few hundred
  (`room_config.max_members`, default 300) keep that bounded.

### Session lifecycle (`ServerLib/session.cpp`)

1. accept onto the next shard → `make_shared<session>` → `manager.add` (counts it, then posts to the shard:
   register in the shard's map → `start()`).
2. `start()` launches the `run()` (receive loop) and `watchdog()` (timeout) coroutines on the shard.
   Both live until `close()`. Sending is not a coroutine (see below).
3. `run()` repeats `read_frame` → `on_frame`. I/O errors and `protocol_error` converge on `close(reason)`.

A session owns a tunnel table (`tunnel id → bound sid`, size 32, 0 = closed). A separate gateway would own this table.

- CONNECT: accepted when the tunnel id and the requested sid's type equal the server sid's type, and the request is
  anycast or exactly the server sid. Recorded in the table and answered with CONNECT carrying the real sid. Otherwise FAILED.
- DATA: FAILED if the tunnel is closed. Otherwise handed to the LOBBY dispatcher.
  `unknown_msgid`/`not_initialized` are logged and ignored; `too_short`/`parse_error` close the connection.
- DISCONNECT: closes the tunnel and replies DISCONNECT only when the sid equals the table value. Closing LOBBY
  leaves the room.
- Heartbeat: NOOPREQ → NOOPRES, PINGREQ → PINGRES.
- Any received packet refreshes the last-receive time.

**Send-queue rules:**

- `send()` enqueues and, when no write is in flight, puts the session on its shard's flush list once.
- A buffer that would take the queue past `MAX_SEND_QUEUE_BYTES` (1 MiB) or `MAX_SEND_QUEUE_FRAMES` (4096) closes
  the connection (`send queue overflow`).
  - Bytes, because memory is what the limit protects. A frame count closed clients that were reading: on Windows a
    write's completion is always posted, so a burst of over 256 broadcasts in one shard queued them all first.
    `test_broadcast_load` failed 9 of 50 Windows Debug runs with a 256-frame limit.
  - The frame cap bounds the recursion of writes that complete inside the call (4096 / 64 = 64 writes).
- A full queue with no write in flight means only that the flush has not run yet. `send()` then writes at once, and
  closes only if the queue is still full. This happens on Linux and macOS, where writes complete inside the call.
- The shard posts one `flush()` to its own `io_context`. It runs after the handlers already queued, so the
  broadcasts that arrived together go out together. A post to its own thread wakes no other thread.
- `flush()` calls `start_write()`: up to `MAX_WRITE_BATCH` (64) queued buffers in one `async_write`. One write per
  frame made `send()` 48% of server CPU at 1000 sessions. Buffers in flight do not count toward the limits.
- `on_write()` closes on error, otherwise writes what was queued meanwhile at once.
- Except `no_buffer_space` (`ENOBUFS`, seen on macOS loopback under load): the kernel is short of memory, and
  asio has no readiness event for it. `retry_write()` drops the bytes already sent from the views and writes the
  rest after `WRITE_RETRY_DELAY` (10 ms). Still failing `WRITE_RETRY_LIMIT` (1 s) after the first failure closes.
  Meanwhile `send()` only queues, so the limits still apply.
- The write uses `bind_immediate_executor(executor())`: a write that finishes inside the call completes there
  instead of posting. Recursion ends within 4096 / 64 writes.
- Do not write inside `send()` otherwise. Tried: the sending thread then wrote to every recipient itself, one frame
  per write, and throughput halved.
- **`batch_` owns the bytes in flight**, because `close()` may clear the queue mid-write.
- A send coroutine that popped after its await touched an empty deque and crashed about one run in five.
  The regression test is `test_close_during_write` in `smoke_test`.
- Never assume a container's state across a co_await or an async completion.
- `shard::room_broadcast_local()` may close a member (queue overflow) while it walks the room's list, so
  `shard::remove()` and `shard::room_local_remove()` defer the erase until the loop ends.

`close()` is idempotent: cancels the watchdog and retry timers, closes the socket, clears the queue and the tunnel table,
leaves the room, removes the session from its shard's map. The object is freed once the map, the running coroutines and a write in
flight drop their references.

### Server start/stop (`ServerLib/server.cpp`)

- `server(server_options)`. Options: `ip`, `port`, `threads`, `sid`, `session_timeout`, `backlog`, `max_sessions`,
  `max_room_members`.
- The constructor registers the LOBBY handlers; a msgid collision throws.
- `init_instance()`: open/bind/listen. The port is held and the OS queues connections; nothing is accepted.
  The queue length is `listen_config.backlog`. A burst of connects larger than the queue gets reset.
  It refuses to start, before opening the socket, when the backlog is above the OS limit
  (`os_limits::listen_backlog_limit()`: Linux `net.core.somaxconn`, macOS `kern.ipc.somaxconn`, 128 by default).
  Where the limit is unknown (Windows) nothing is checked. A stock macOS therefore needs a lower `backlog` or
  `sudo sysctl -w kern.ipc.somaxconn=<n>`.
  It also refuses when `max_sessions` plus a reserve of 64 exceeds the open-files limit
  (`os_limits::open_files_limit()`, `ulimit -n`; unchecked on Windows). A stock macOS shell allows 256, so run
  `ulimit -n 1064` or more first, or lower `max_sessions`. Connections above `max_sessions` are closed right after
  accept; the log shows the first and then every 1000th.
- `start()`: the signal handler, the accept coroutine and the worker threads, then returns immediately.
  Throws `std::logic_error` without `init_instance()`.
- `stop()`: posts "close the acceptor + cancel the retry timer + close every session + release the work guards"
  to shard 0. Non-blocking.
- The accept loop and the signal handler run on shard 0 too, so they never run at the same time as `stop()`.
  A failed accept is logged and retried after 100 ms, because a failure such as running out of descriptors lasts
  until something is freed.
- Each shard's `io_context` holds a work guard from `start()` to `stop()`, so a shard with no sessions keeps running.
- `wait()`: join.
- `exit_instance()`: closes the listen socket. After `wait()`, or when `start()` never ran.
- SIGINT/SIGTERM arrive through `signal_set` and call `stop()`.
- Port 0 picks an ephemeral port; read it with `port()` (for tests).
- `init_instance()` sets `reuse_address(true)` so a restart is not blocked by connections in TIME_WAIT.
  - Linux and macOS: a port another server is listening on still fails the bind, so the listen phase fails
    with exit code 2.
  - Windows: `SO_REUSEADDR` lets the bind succeed, so a second server on the same port starts without an error
    (checked 2026-12-09). Known limitation.
- One server plays both gateway and LOBBY backend. Splitting the gateway into its own process and designing the
  server-to-server segment come later (issue #13). A gateway per region is issue #19; the sid's `idc` part is kept for it.

### Lifecycle method names

Every object that has a lifecycle uses these names, always in pairs:

| Method | Meaning | Undone by |
|---|---|---|
| `pre_init_instance` | What everything else needs first: take and validate the config, start the logger, check dependencies | `exit_instance` |
| `init_instance` | Acquire resources: DB connections, assets, register handlers, bind/listen sockets (no accept yet) | `exit_instance` |
| `start` | Begin running: threads, accept, timers, connections to other servers | `stop` |

- `exit_instance` releases what `init_instance` and `pre_init_instance` acquired, in reverse; `stop` ends
  what `start` began (and joins). Teardown runs in reverse order of set-up.
- Connection objects (`session`, the client sessions) use `start`/`close`: closing a socket is the
  domain term and ends everything the session started.
- Exit codes are small positive numbers, one per lifecycle method that can fail (1 config/logger, 2 init, 3 start).

### Clients

- Both run three coroutines on a single-threaded `io_context`: receive loop, heartbeat, and (DummyClient) a chat timer.
- Sending is the synchronous `write_frame`.
- Received DATA goes through the client's own `message_dispatcher` to member-function handlers.
- `NetworkClient` reads stdin on the main thread and hands lines to the io thread with `asio::post`.

## Tests

Nine are registered with CTest.

- `wire_test`, `smoke_test`, `app_test`, `dummy_client_test`, `chat_test`, `load_test`,
  `contract_single_test`, `contract_gateway_test` - executables; see "Projects".
- `check_vs_sync` - a CMake script (`tests/check_vs_sync.cmake`) that checks the vcxproj and CMake source lists
  match. Not visible in the VS solution.

```
ctest --preset windows-msvc                                   # all
ctest --preset windows-msvc -R smoke_test --output-on-failure  # one
.\build\vs\Debug\bin\smoke_test.exe                            # run the VS build directly
```

- Every test calls `test_support::init()` (`tests/test_support.h`) or, when it builds on wirecore,
  `wirecore::testing::init()` on the first line of `main()`. A new test executable must do the same.
  - Turns off output buffering.
  - On Windows, CRT assertions, `abort` and access violations go to stderr **without a dialog**.
- Investigate intermittent failures by running the executable dozens of times and counting failures
  (a PowerShell `for` loop collecting `$LASTEXITCODE`).

### Interactive paths

Not covered by the automated tests, because their stdin is not a console.

- Typing Korean into the Windows console (`console::read_line`): confirmed by the user (2026-09-19).
- ESC on the Windows server (`console::key_watcher`): confirmed by the user (2026-09-19).
  ESC → sessions closed → `server stopped` → exit code 0.
- The POSIX path of `common/console.h` (termios, poll-based ESC watcher) on Linux (WSL2) and macOS, 2026-12-25,
  driven through a pseudo-terminal:
  - A lone ESC stops the server with exit code 0 and logs `ESC pressed: stopping`.
  - Arrow keys (`ESC [ A`), F1 (`ESC O P`) and letters do not stop it.
  - After exit the terminal has `icanon` and `echo` again.
  - With stdin a pipe the watcher is inactive (no prompt), and SIGTERM still exits with 0.
  It has not been exercised with real key presses; automated runs have a non-console stdin, so it stays inactive.

## Change procedures

**Adding a message.** The msgid is automatic.

1. Define it in `ProtoLib/chat.proto`.
2. Write `void on_xxx(session&, const chat::xxx&)` in `ServerLib/lobby_service.cpp` and add one `regist` line
   to `register_lobby_handlers`.
3. In the clients, `lobby_.regist(&client_session::on_xxx)` in the constructor.
4. Update `docs/protocol.md` section 8 (including the msgid value).

**Changing the wire** (`docs/protocol.md` section 15.3). Every client must change with it.

1. Edit `wire.h`/`frame.h`.
2. Confirm `wire_test` fails, then update its expected bytes.
3. Update the tables and section 11 examples of `docs/protocol.md`, and the wire protocol section of this
   document. `test_documented_examples` in `wire_test` checks the examples against the implementation.

**Changing the start-up phases.** Add one row to `PHASES[]` in `ServerLib/server_app.cpp`, the two member
functions, and one `phase_id` value at the same position; a `static_assert` keeps the table and the enum the same
size. Update the phase table in this document, the diagrams in `docs/startup.md`, and the expected traces in
`tests/app_test.cpp`.

Adding source files, `.proto` files and verifying a change: `docs/build.md`, "Change procedures".

