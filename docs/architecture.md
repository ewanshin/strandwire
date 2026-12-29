# Architecture

English | [한국어](architecture.ko.md)

What the code is and how it runs: the two server processes, the projects, how `ChatServer` keeps sessions and rooms,
the clients, and what the tests check. The messages are in `docs/protocol.md`; building and running is in
`docs/build.md`.

The gateway, the backend framework and the link between them are wirecore's. Their design is in
[wirecore's `docs/architecture.md`](https://github.com/ewanshin/wirecore/blob/master/docs/architecture.md). This document
describes what is in this repository.

## Overview

A TCP chat service and two clients on standalone asio 1.38.2 + C++20 coroutines. The server side is two processes:

```
client -- TCP, LPN --> GatewayServer -- ZeroMQ link --> ChatServer
```

| Process | From | Does |
|---|---|---|
| `GatewayServer` | wirecore | Client connections, framing, heartbeats, timeouts, send queue limit. Forwards tunnel DATA over the link |
| `ChatServer` | `ChatServer/`, `ChatLib/` | Login, chat, rooms, room list (`docs/protocol.md` section 8). Listens for gateways on `bind_port` |

- wirecore is a separate public repository, <https://github.com/ewanshin/wirecore>, and the one git submodule here
  (`third_party/wirecore`). It holds the server code that does not depend on the application.
- wirecore's own submodules are the third-party libraries: asio, protobuf (`v3.21.12`), spdlog (`v1.17.0`, header-only)
  and libzmq (`v4.3.5`).
- All strings are UTF-8 and log strings are English.

### Versions

| Tag | Date | What |
|---|---|---|
| `v0.2.0` | 2026-09-19 | asio + CMake, LPN framing + protobuf |
| `v0.3.0` | 2026-09-22 | The duplicate length field removed, `type_` flattened to one operation per value (wire change) |
| `v1.0.0` | 2026-12-22 | One server process, `NetworkServer`, with phased start-up and an environment file |
| `v1.1.0` | 2026-12-28 | Chat rooms. `ChatServer` behind `GatewayServer` next to `NetworkServer`. The last version with `NetworkServer` |
| `v2.0.0` | 2026-12-28 | `GatewayServer` + `ChatServer` only, `NetworkServer` removed (the server executables and configuration files change) |

The client wire did not change when `NetworkServer` was removed. The design of that server is in `docs/architecture.md`
of the tag `v1.1.0`.

## Projects

One folder = one CMake target = one vcxproj, all with the same name. The exception is `tests/` (five executables).

| Project | Kind | Folder | Depends on | Summary |
|---|---|---|---|---|
| `ProtoLib` | static lib | `ProtoLib/` | protobuf, wirecore (proto) | `.proto` files and generated code |
| `ChatLib` | static lib | `ChatLib/` | ProtoLib, wirecore (backend) | The LOBBY service: login, chat, rooms |
| `ChatServer` | executable | `ChatServer/` | ChatLib, wirecore (common) | `main()` around `ChatLib` and wirecore's `backend_app` |
| `NetworkClient` | executable | `NetworkClient/` | ProtoLib, wirecore (common, lpn, logging) | Interactive console chat client |
| `DummyClient` | executable | `DummyClient/` | ProtoLib, wirecore (common, lpn, logging) | Load-test client |
| `wire_test` | test | `tests/` | ProtoLib, wirecore (lpn, testing) | Byte examples and msgids of `docs/protocol.md` |
| `dummy_client_test` | test | `tests/` | wirecore (common, lpn, testing) | DummyClient options, echo payload, rooms, progress lines |
| `chat_test` | test | `tests/` | ChatLib, wirecore (gateway, testing) | `ChatLib` behind a gateway, in one process |
| `load_test` | test | `tests/` | ChatLib, wirecore (gateway, testing) | The same pair under load and abuse, and at start-up |
| `contract_gateway_test` | test | `tests/` | ChatLib, wirecore (gateway, testing) | The LOBBY contract of `docs/protocol.md` section 8 |

The build also makes wirecore's `GatewayServer` and `EchoServer`. `EchoServer` is the backend for measuring the gateway
alone.

Other folders and files:

- `strandwire.sln`, `strandwire.props`, `strandwire.config.props` - the hand-maintained VS solution and its shared
  property sheets.
- `tools/bench_gateway.sh` - loads `GatewayServer` with its backend, `ChatServer` or `EchoServer`
  (`docs/benchmark.md`).
- `tools/bench.sh` - the same for the comparison servers of `bench/` (`docs/specs/bench-servers.md`).
- `.github/workflows/ci.yml` - GitHub Actions build and test on three OSes (`docs/build.md`, "GitHub Actions").
- `docs/specs/` - design documents, kept as they were written.

### ProtoLib

Static library of the `.proto` files (`chat.proto`, `error_code.proto`, `chat_config.proto`) and the protoc-generated
code.

- Generated code is not committed. CMake puts it in `<build>/ProtoLib/gen`, VS in `build\vs\gen`.
- Consumers write `#include "chat.pb.h"`.
- Package and message names determine the msgid. **Renaming changes the wire contract.**
- Conventions: `docs/protocol.md` section 8. Error codes come in ranges of 100 per domain (section 9).

## ChatServer

`main.cpp` gives wirecore's `backend_app` two functions: `load_chat_file`, which reads the environment file, and one
that makes the `chat_service` of each shard. `backend_app` does the rest: command line, logger, link, threads, stop.
Start, failure and stop are in `docs/startup.md`.

```
ChatServer    --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer/chat_config.example.json
GatewayServer --ip 127.0.0.1 --sid 0.0.2.1  --config ChatServer/gateway_config.example.json
```

- The command line says who the instance is (`--ip`, `--sid`) and where its environment file is (`--config`). Everything
  else is in the file, so there is no precedence between them.
- The gateway's file names the backend: `"backends":[{"sid":"0.0.11.1","endpoint":"tcp://127.0.0.1:19200"}]`. Its keys
  are in wirecore's `docs/architecture.md`, "GatewayServer".
- Ctrl+C, SIGINT and SIGTERM stop either server with exit code 0.

Environment file (schema `ProtoLib/chat_config.proto`). An unknown key is refused first, on its own. Then all values
out of range are reported together. 0 means the default for `threads` and `session_timeout_ms`.

| Key | Meaning | Default |
|---|---|---|
| `log.level`, `log.dir`, `log.console` | trace..fatal or off; folder of the daily log file; console output | `info`, none (no file), `true` |
| `link.*` | PING period, dead time, queue length, ZeroMQ threads | wirecore's |
| `bind_port` | Port of the link, 1..65535 | required |
| `session_timeout_ms` | A session with no record for this long is closed | 15000 |
| `threads` | Shards, one thread each, 1..256 | 1 |
| `room.max_members` | Room size limit, 1..65535 | 300 |
| `linger_ms` | How long a session stays after its tunnel closes. 0 is off | 30000 |

### ChatLib

| File | Holds |
|---|---|
| `chat_service.h` | `chat_service`, the message handlers and the posts between shards. One per shard |
| `chat_rooms.h` | `chat_rooms`, the rooms as one shard sees them. No threads, no sockets |
| `chat_shared.h` | `chat_shared`, what the shards share: the options, the player id counter, the way to the other shards |
| `chat_options.h` | `chat_options` and `load_chat_file` |

### Sessions and threads

- A session is one LOBBY tunnel: (gateway sid, tunnel, ctx). ctx names the client connection on its gateway.
- A session lives on one shard of `ChatServer`, picked by a hash of that key. A shard is one thread with one
  `io_context`.
- Session and room state is touched only on its shard's thread, so it needs no mutex. The one shared value that
  changes is the player id counter, an atomic.
- Anything for another shard is posted to it with `asio::post`.
- State may change between a post and its answer: the session can close or leave meanwhile. An answer carries the
  session's key and a ticket, and one that no longer matches is dropped.

### Rooms

- A room is owned by shard `room_id % threads`. The owner alone keeps the member list, so the size check, joins, leaves
  and lines are ordered there. The other shards keep only their own members.
- Join: the session's shard marks it joining and posts to the owner. The owner checks the limit, adds the member and
  notifies the others. It posts back, and the session's shard sends `join_room_res`.
- Chat: the session's shard posts the encoded line to the owner. The owner posts it once to each shard that has
  members. Each of those shards sends one MULTICAST record per gateway with members, the ctxs ascending.
- So one line costs at most shards × gateways records, whatever the member count. The gateway makes one LPN frame of
  a record and shares it among the recipients.
- Leave: the session's shard removes it from its own list first, so no later room message reaches it, then posts to
  the owner.
- Room list: the session's shard asks every shard for the rooms it owns, and the last answer sorts and sends the list.
- With one thread every post stays on that thread. One thread was enough for the loads in `docs/benchmark.md`.

Ordering: **every record to one session is sent by that session's shard.** So:

- `chat_res` arrives before the sender's own `chat_noti`.
- No room message arrives before `join_room_res` or after `leave_room_res`.
- Every member sees a room's messages in the same order.

### Linger

- DISCONNECT of the LOBBY tunnel detaches the session. It leaves its room at once, and the other members get
  `room_member_noti{joined=false}`.
- A CONNECT on the same connection within `linger_ms` reattaches it: still logged in, in no room.
- When the time ends, the session closes and the login is gone.
- `ChatServer` logs `disconnected` when the tunnel closes and `logged out` with the reason when the login is gone.
  Both are at info level, like `login ok`, and only for logged-in sessions. With `linger_ms` 0 there is only
  `logged out`.
- A new connection is a new ctx, so a new session.

### Overload

- A client that reads too slowly is closed by the gateway when its send queue would pass 1 MiB or 4096 frames. The other
  clients are not affected.
- On the link each side queues at most `link.sndhwm` messages for the other (default 10000). A message is a batch,
  usually up to 256 KiB: about 2.5 GiB. A single larger record goes alone.
- A send past that is refused, and the sender declares the other side dead. It logs `send refused`.
- When the gateway falls that far behind, `ChatServer` drops every session of that gateway. The gateway then sees
  silence and closes their LOBBY tunnels.
- Batches the shards hand over for a dead peer are counted in `dropped_batches` of the link stats line.

## Clients

- Both run three coroutines on a single-threaded `io_context`: receive loop, heartbeat, and (DummyClient) a chat timer.
- Sending is the synchronous `write_frame`.
- Received DATA goes through the client's own `message_dispatcher` to member-function handlers.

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

The load-test client. The automated tests do not cover sustained load; after changing the server's threading or
send path, verify with this.

- N sessions on a single-threaded `io_context`.
- One read takes the frames that have arrived, up to 1 KB, so that the client is not the limit before the servers.
- Per session: open the tunnel → log in as `UserName<n>` → random delay of 0..interval-1 ms → repeat:
  1. Join a random room of 1..`--rooms`, not the previous one. `ROOM_FULL`: wait one interval and pick another.
  2. Chat `--chats-per-room` lines, one per interval.
  3. Wait one interval, so the last line's echo arrives, then leave.
- Heartbeats too.
- Each chat line ends with `#<seq>`. When the session receives its own line back (`chat_noti` with its name and a
  pending `<seq>`), the round trip is one latency sample. The wire does not change.
- Options: `--ip --port --session --duration --interval-ms` (default 1000) `--first-index` (default 1001)
  `--rooms` (default 10) `--chats-per-room` (default 10) `--room-size` (default 0) `--mode chat|echo|idle`
  (default chat) `--window` (default 1) `--payload-bytes` (default 32) `--bind-ip` `--report-sec` (default 5)
  `--log-level` `--log-dir`.
- `--room-size N` with N > 0: each session joins room `(<n> - first-index) / N + 1` once and keeps chatting there.
  `--rooms` and `--chats-per-room` are ignored.
- `--mode echo` sends stamped DATA instead of chat and `--mode idle` only heartbeats. They need a server that
  echoes DATA, such as wirecore's `EchoServer` behind `GatewayServer` (`tools/bench_gateway.sh`).
- `--rooms 0` chats without joining, for the servers under `bench/`, which have no rooms. `ChatServer`
  answers it with `NOT_IN_ROOM`. `--chats-per-room 0` never leaves the first room.
- `--first-index` is the first `<n>` of `UserName<n>`. Several processes against one server need disjoint ranges.
- While it runs it logs one progress line every `--report-sec` seconds, whatever the session count. 0 turns it off.

  ```
  start: 100 sessions -> 127.0.0.1:10000, 10 rooms, 10 lines per room, a line every 1000 ms, until Ctrl+C
  all 100 sessions logged in after 0.2 s
  [   5s] connected 100/100 | in rooms 100 | joins 100 | sent 91/s | received 985/s | p50 1.2 ms p99 4.0 ms
  [  10s] connected 63/100 (37 lost) | in rooms 63 | joins 28 | sent 70/s | received 520/s | p50 1.1 ms p99 3.8 ms
  ```

  - `connected`: sessions logged in and still open, of all. `lost`: sessions closed by the server or an error.
  - `in rooms`: sessions in a room now. `joins`, `p50`, `p99`: since the previous line.
  - `sent`, `received`: per second since the previous line.
  - `echo` has no rooms in the line. `idle` has only `connected`.
  - The lines are at info level: `--log-level warn` hides them. There is no line per join, leave or chat.
- Only the first 5 session failures are logged as errors. The rest are at debug level and counted in `lost`.
- `--duration` (seconds) 0 runs until Ctrl+C or until every session is closed. Otherwise the run ends after that time.
- At the end, after Ctrl+C too, it prints one statistics line as the last line of stdout:
  `sessions logged_in connected chats_received throughput_msg_per_s latency_p50_ms latency_p99_ms latency_samples
  rooms_joined room_full member_notis` (`key=value`, parsed by the bench scripts).
  - `room_full` counts joins answered `ROOM_FULL`; `member_notis` counts `room_member_noti` received.
  - `connected` counts sessions still open at the end. Fewer than `logged_in` means the server closed some.
  - `throughput_msg_per_s` is `chats_received` over the whole run, including the connect and login ramp.
  - Latency percentiles are nearest-rank over all samples; 0 when there are none.
- Exit code 0 when every session logged in. Usable as a pass/fail check in scripts.
- One process is a single thread with synchronous writes. Above about 100k received messages per second it can
  become the bottleneck before the server; split the load with `--clients` of the bench scripts (`docs/benchmark.md`).

## Strings and the console

- Under proto2, protobuf only logs an error for a string that is not UTF-8 and lets it through. `ChatServer` checks
  names and chat text with `utf8::is_valid` and refuses them.
- The Windows console delivers input in the active code page (CP949 on Korean systems). `NetworkClient` converts with
  the helpers of wirecore's `common/console.h`:
  - `console::read_line` - `ReadConsoleW` → UTF-8 on a console, pass-through on a pipe.
  - `console::arg_to_utf8` - command-line arguments. The servers convert all of theirs with `console::utf8_args`.
  - `console::init_utf8_output` - switches the console output code page to UTF-8 and restores it at exit.
- Switching the console **input** code page to UTF-8 is not used: older conhost delivers Korean as NUL.
- Logging goes through one macro per module: `server_log` (wirecore) in `ChatLib`, `client_log` in each client folder's
  `client_log.h`. Logging before `start()` or after `stop()` is silently dropped.

## Lifecycle method names

Every object that has a lifecycle uses these names, always in pairs:

| Method | Meaning | Undone by |
|---|---|---|
| `pre_init_instance` | What everything else needs first: take and validate the config, start the logger, check dependencies | `exit_instance` |
| `init_instance` | Acquire resources: DB connections, assets, register handlers, bind/listen sockets (no accept yet) | `exit_instance` |
| `start` | Begin running: threads, accept, timers, connections to other servers | `stop` |

- `exit_instance` releases what `init_instance` and `pre_init_instance` acquired, in reverse; `stop` ends
  what `start` began (and joins). Teardown runs in reverse order of set-up.
- Connection objects (the client sessions) use `start`/`close`: closing a socket is the domain term and ends everything
  the session started.
- Exit codes are small positive numbers, one per lifecycle method that can fail (1 config/logger, 2 init, 3 start).
  An exit status is 8 bits on POSIX and an unsigned 32-bit value on Windows, so a negative code shows up as 255 or
  4294967295.

## Tests

Six are registered with CTest: the five executables of "Projects" and `check_vs_sync`, a CMake script
(`tests/check_vs_sync.cmake`) that checks that the vcxproj and CMake source lists match.

```
ctest --preset windows-msvc                                   # all
ctest --preset windows-msvc -R chat_test --output-on-failure  # one
.\build\vs\Debug\bin\chat_test.exe                            # run the VS build directly
```

- `chat_test`, `load_test` and `contract_gateway_test` start wirecore's gateway and `ChatLib`'s backend in one process
  (`tests/chat_host.h`) and connect over real TCP sockets on ephemeral ports. Set one as the start-up project in VS to
  debug the server code.
- Every test calls `wirecore::testing::init()` on the first line of `main()`. A new test executable must do the same.
  - Turns off output buffering.
  - On Windows, CRT assertions, `abort` and access violations go to stderr **without a dialog**.
- No framework, just a `CHECK` macro (prints the location and exits with code 1 on failure).
- Investigate intermittent failures by running the executable dozens of times and counting failures
  (a PowerShell `for` loop collecting `$LASTEXITCODE`).
- The wire, the link, the gateway and the backend framework are tested in wirecore's own repository.

### wire_test

**Its expected byte strings are the contract with every client.** Change them only when a message is changed on
purpose. It encodes the messages of `ProtoLib/chat.proto` and compares them with the examples of `docs/protocol.md`
section 11 and the 12 msgid values of section 8 (`test_documented_examples`).

### contract_gateway_test

Checks the rows of the reply tables in `docs/protocol.md` section 8 (`tests/contract/lobby_scenarios.cpp`), seen only
from a client. The scenarios include no server header, so they check the wire and not the implementation.

### chat_test

| Test | Checks |
|---|---|
| `test_load_chat_file` | Keys, defaults and refused values of the environment file |
| `test_login_chat_one_room`, `test_replies` | Login, chat, UTF-8 Korean, CP949 bytes refused, every other reply |
| `test_rooms_across_shards`, `test_ordering_join_leave` | Members on several shards; the ordering rules |
| `test_room_full`, `test_room_list`, `test_room_id_edges` | The size limit, the list, the largest and smallest ids |
| `test_bad_payload_closes` | A message that does not parse closes the connection |
| `test_reopen_keeps_login`, `test_reopen_after_linger_is_logged_out` | Linger |
| `test_close_during_cross_shard_join`, `test_linger_end_after_abandoned_join` | A session that goes away while its join is on another shard |

### load_test

| Test | Checks |
|---|---|
| `test_send_queue_overflow` | A client that stops reading is closed after 40-90 lines of 32 KiB, depending on the OS's socket buffers. The sender in the same room stays and gets every `chat_res` |
| `test_broadcast_load` | 40 clients in one room send 25 lines each at once. Every client receives all 1000, each sender's in order |
| `test_close_during_write` | The gateway closes a session while its answer is being sent, 100 times |
| `test_fuzz_frames` | 150 connections send 1-12 random frames each (fixed seed). The bytes decide what must follow: a malformed frame closes the connection, legal ones get every heartbeat answered unless `ChatServer` refuses a payload, and a partial frame is waited for. A client already in a room chats during every round and is still there afterwards |
| `test_max_sessions_enforced` | A connection above the limit is closed. The ones inside stay |
| `test_backlog_above_os_limit`, `test_max_sessions_above_file_limit` | Limits the OS cannot hold are refused before the port is taken. Skipped on Windows, which has no such limits |
| `test_connect_before_start` | A client that connects between `init_instance()` and `start()` is served once `start()` ran |
| `test_unknown_type_and_ping` | An unknown packet type is ignored; PINGREQ gets PINGRES |
| `test_log_folder_that_cannot_be_made` | `ChatServer` does not start without the log file it was asked for |

Sustained load is not covered by the tests. Use `DummyClient` after changing threads or the send path.

### Checked by hand

The tests' stdin is not a console, so these are not covered: typing Korean into the Windows console
(`console::read_line`), confirmed by the user (2026-09-19).

## Change procedures

**Adding a message.** The msgid is automatic.

1. Define it in `ProtoLib/chat.proto`.
2. In `ChatLib/chat_service.cpp`, write `on_xxx(const chat::xxx&)` in `chat_service::call` and add one `lobby_.regist`
   line in the constructor.
3. In the clients, `lobby_.regist(&client_session::on_xxx)` in the constructor.
4. Update `docs/protocol.md` ("Adding a message"), `wire_test` and the contract scenarios.

**Changing the wire.** The wire is wirecore's: follow section 15.3 of its `docs/protocol.md`, then move the submodule
here. Every client must change with it.

**Adding a configuration key.** Add it to `ProtoLib/chat_config.proto`, read and check it in `load_chat_file`, and add it
to `ChatServer/chat_config.example.json`, the usage text in `ChatServer/main.cpp`, `test_load_chat_file` and the table
in this document.

Adding source files, `.proto` files and verifying a change: `docs/build.md`, "Change procedures".

## Origin

- A reduced rewrite of zeliard/EasyGameServer (MIT, 2013). Its notice is in `NOTICE`.
- 2020, first version: WinSock2 overlapped I/O + APC server.
- 2026-09-17: complete rewrite on asio + CMake.
- 2026-12-27: the shared server code moved to wirecore; the chat service moved behind the gateway.
- DummyClient's behaviour (chat every second after login, `UserName<n>` names) comes from EasyGameServer.
