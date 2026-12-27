# Chat server on wirecore design

English | [한국어](2026-12-27-chat-server-design.ko.md)

- Written: 2026-12-27
- Scope: stage 2 of the move to wirecore. Part 2a is designed here in full. Part 2b is fixed in outline only.

## 1. Intent

strandwire becomes two processes on the wirecore core: wirecore's `GatewayServer` in front, a new `ChatServer`
behind it, joined by wirecore's ZeroMQ link. A client sees the same chat service as before: login, chat, rooms,
room list. The single-process server (`NetworkServer`, `ServerLib`) is kept until the new pair is shown to behave
the same and is measured against it. Then it is tagged and deleted.

- strandwire is a public showcase. The result must read as one clean project, not two side by side.
- The client contract does not change. Existing clients work against the gateway unchanged.

## 2. Goals, non-goals, anti-goals

Goals:

- `ChatServer` answers every LOBBY message as `docs/protocol.md` section 8 says, with the same ordering guarantees.
- A login survives closing and reopening the LOBBY tunnel on the same connection within a linger time (section 6.1).
- One contract test suite passes against both the single server and gateway + `ChatServer`.
- Measurement stage 2 (chat logic cost against the EchoServer baseline) and stage 3 (gateway + `ChatServer`
  against the single server) are recorded in `docs/benchmark.md`. There is no pass bar: 2a ends when the numbers
  are recorded.
- After 2b, strandwire has no server code of its own except `ChatLib` and `ChatServer`.

Non-goals:

- Several `ChatServer`s, room distribution between servers, server discovery.
- Any client wire change, any link wire change.
- New chat features.

Anti-goals:

- A change to wirecore that only strandwire needs. A wirecore change is made only when any backend can use it, is
  pushed in wirecore first (CI green), and strandwire then moves its submodule to that commit. Part 2a needs one
  such change: session linger (section 6.1).
- `ChatServer` behaviour that differs from the single server where a client on an open LOBBY tunnel can see it.
  Differences at the tunnel and connection level are the gateway's, already listed in wirecore's
  `docs/protocol.md` section 5 (for example, the first DATA on a closed tunnel opens it).

## 3. Constraints

- Client wire: `docs/protocol.md` (wirecore holds the same table in its `docs/protocol.md`). Frozen.
- wirecore (public, `github.com/ewanshin/wirecore`) is taken as the submodule `third_party/wirecore`, at a commit
  whose CI passed. Today: `1a5850c`.
- wirecore's third-party libraries (asio, protobuf, spdlog, libzmq) are used for everything, the single server
  included. strandwire's own `third_party/asio`, `third_party/protobuf` and `third_party/spdlog` submodules are
  removed in 2a: they are the same commits, and two `add_subdirectory` of protobuf would clash.
- Both build systems (CMake and the VS solution) build everything. Windows, Linux (WSL2) and macOS are checked.
- Repository rules as before: comments English then Korean, EN/KO document pairs, clang-format, lifecycle names,
  `--ip --sid --config` on the command line and everything else in the config file.

## 4. Approaches

| Approach | What it is | Trade-off |
|---|---|---|
| A. Two parts (chosen) | 2a adds `ChatServer` and the gateway clients next to the single server, checks the contract on both and measures. 2b tags and deletes the single server and rewrites the documents. | The comparison target is in the same tree while it is needed. Two reviews. |
| B. One part | Delete the single server at once; build the old one from the tag for stage 3. | Fewer commits; the contract check and stage 3 need a second tree. |

The user chose A.

## 5. Part 2a: layout

| Folder | Target | Change |
|---|---|---|
| `third_party/wirecore` | wirecore's targets | New submodule. CMake: `add_subdirectory`. VS: its projects are added to `strandwire.sln` |
| `ChatLib/` | `ChatLib`, static library | New. `chat_service` (a wirecore `shard_service`), rooms, the LOBBY handlers |
| `ChatServer/` | `ChatServer`, executable | New. `main.cpp` only, on wirecore's backend lifecycle |
| `ProtoLib/` | `ProtoLib` | Gains `chat_config.proto`, which imports wirecore's `base_config.proto` |
| `NetworkClient/`, `DummyClient/` | as now | Rebuilt on wirecore's libraries (section 7) |
| `NetworkServer/`, `ServerLib/`, `LogLib/`, `common/` | as now | Unchanged in 2a; still build and still tested |

- The two code bases live side by side in 2a. They do not collide: include paths (`"common/lpn/..."` against
  `"wirecore/lpn/..."`), namespaces and target names all differ. No target links both.
- `GatewayServer` and `EchoServer` are built from the submodule and used as they are.
- `ProtoLib`'s protoc gets wirecore's `wirecore/proto` as an extra import path, in CMake and in the VS project, so
  that `chat_config.proto` can import `base_config.proto`.

## 6. Part 2a: `ChatServer`

Command line: `ChatServer --ip <ip> --sid <sid> --config <file>`, like `EchoServer`.

Config file (`chat_config`):

| Key | Meaning | Default |
|---|---|---|
| `log` | `log_config` from `base_config.proto` | as in `EchoServer` |
| `link` | `link_config` from `base_config.proto` | as in `EchoServer` |
| `bind_port` | port of the link ROUTER, required | - |
| `session_timeout_ms` | as in `EchoServer` | as in `EchoServer` |
| `threads` | number of shards | as in `EchoServer` |
| `room.max_members` | room size limit | 300 |
| `linger_ms` | how long a session stays after its tunnel closes (6.1) | 30000 |

Behaviour:

- A session is one LOBBY tunnel: key (gateway sid, tunnel, ctx). ctx names the client connection on its gateway, so
  reopening the LOBBY tunnel on the same connection gives the same key. A session pins to a shard by the key's hash
  (wirecore).
- A session opens on CONNECT. It closes when its linger time ends after a DISCONNECT, on session expiry, and when
  its gateway dies or restarts.
- A DATA payload is one LPN message body (msgid + protobuf). `chat_service` decodes it with wirecore's
  `lpn::message_dispatcher` and calls the handler. A payload that does not parse closes the session with a CLOSE
  record.
- Handlers and their replies are `docs/protocol.md` section 8, one for one: `login_req`, `chat_req`,
  `join_room_req`, `leave_room_req`, `room_list_req`, and the notices `chat_noti` and `room_member_noti`.
- Player ids: one counter shared by all shards, starting at 1, as in the single server (an atomic, no mutex).
- Rooms:
  - The owning shard of a room is `room_id % threads`. It alone keeps the member list, so joins, leaves and the
    room's lines are ordered there.
  - Other shards keep only their local members of each room.
  - A line of a room goes from the owner with one post to each shard that has members. Each of those shards sends
    one MULTICAST record per gateway that has members, with the ctxs ascending. So one line costs at most
    (shards × gateways) records, whatever the member count.
  - A session that closes in a room leaves it, and the others get `room_member_noti{joined=false}`.
- Ordering, the same as the single server and for the same reason: **every record to one session is sent by that
  session's shard.**
  - `chat_res` before the sender's own `chat_noti`.
  - No room message before `join_room_res` or after `leave_room_res`.
  - Every member sees a room's notices in the same order.
- Replies (`*_res`) are DATA records. Notices are MULTICAST records, also with one recipient.
- How a service reaches the other shards: `ChatServer`'s `main` hands every `chat_service` the list of shards after
  `backend_server` is built (`backend_server::shard(i)`, `backend_shard::executor()`). No wirecore change is
  expected for this.

### 6.1 Session linger (wirecore change, first)

User decision: a closed LOBBY tunnel does not end the session at once. The backend keeps it for a while and knows
that it is disconnected. Reopening within that time keeps the login.

- wirecore's backend gets a linger time per server (config key `linger_ms`; 0 keeps today's behaviour, so
  `EchoServer` is unchanged).
- On a DISCONNECT record the framework answers DISCONNECT as now, marks the session detached and starts its linger
  timer. The service is told (`on_detach`).
- A CONNECT for a detached key within the linger time reattaches it: the framework answers CONNECT and the service
  is told (`on_reattach`), with its `service_session` as it was.
- The linger time ending, session expiry and the gateway's death or restart close a detached session as now
  (`on_close`).
- Nothing is sent to a detached session: DATA and MULTICAST to it are dropped by the framework.
- The callback names are the builder's.

`ChatServer` on detach (user decision): the session leaves its room at once, and the other members get
`room_member_noti{joined=false}`, as in the single server. The login (player id, name) stays. On reattach the client
is logged in and in no room. When the linger time ends, the session closes and the login is gone.

- The single server keeps a login until the connection closes; `ChatServer` keeps it until the connection closes or
  the linger time ends after the tunnel closed. A client that reopens within the linger time sees no difference.
- A whole connection closing ends every tunnel with DISCONNECT. A new connection gets a new ctx, so its sessions
  are new; the old ones end when their linger time does.

### 6.2 Link overload (accepted limit)

User decision: accepted in 2a, measured and documented.

- A client that reads too slowly is disconnected by the gateway's send queue limit, as by the single server.
- When the gateway itself falls behind by more than the link's `sndhwm` messages (each up to 256 KiB), the backend's
  link refuses a send and declares the gateway dead. `ChatServer` then drops every session of that gateway, attached
  and detached. The single server has no such case.
- The gateway declares the silent backend dead after `dead_after` and ends the tunnels.
- Batches handed over for a dead peer count in `dropped_batches`.
- The refused send itself is not counted in `dropped_batches`, so `connected` must also equal the session count.
- Every measurement records `dropped_batches` of each process; it must be 0. `docs/architecture.md` states the
  limit.

## 7. Part 2a: clients

- `NetworkClient` and `DummyClient` move to wirecore's libraries: `wirecore::common`, `wirecore::lpn`,
  `wirecore::logging`.
- `DummyClient` gains the modes the gateway measurement needs:

| `--mode` | Behaviour |
|---|---|
| `chat` (default) | Chat load, as now |
| `echo` | closed-loop with a window of `--window` W, or open-loop with `--window 0` and one message every `--interval-ms`; size `--payload-bytes` |
| `idle` | Heartbeats only |

- `--bind-ip` sets the source address (concurrent connections over loopback aliases).
- For stage 2 the chat load must give rooms of exactly N members: `DummyClient --mode chat` gets an option that
  fills rooms in order instead of choosing them at random. The name is the builder's.
- Both clients keep working against the single server: the client wire is the same.

## 8. Part 2a: tests

| Test | What it checks |
|---|---|
| `chat_test` (new) | `ChatLib` in process: the handlers, rooms across shards, the ordering rules, close on a bad payload, detach and reattach |
| contract test (from `smoke_test`) | One scenario list run against the single server and against gateway + `ChatServer`, with the same expected messages |
| `dummy_client_test` (new) | `DummyClient`'s options and echo payload |
| wirecore's `backend_test` | Gains the linger cases: reattach within the time, close after it, gateway down while detached, `linger_ms` 0 as today |
| `wire_test`, `app_test`, `smoke_test` | Unchanged in 2a |

- Every test `main()` calls the dialog-free init first (`wirecore::testing::init()` for the new ones).
- The contract test is the proof that the two servers behave the same, on an open LOBBY tunnel and on a reopen
  within the linger time.
- The two servers cannot share a process: both define a global `server_log`. So the contract test is one scenario
  source built into two executables, one hosting the single server and one hosting gateway + `ChatServer` in
  process (wirecore's `gateway_test` shows how).

## 9. Part 2a: measurement

On WSL2 `linux-release`, recorded in `docs/benchmark.md`:

| Stage | Setup | Reads |
|---|---|---|
| 1 | gateway + `EchoServer` | The baseline, measured again in this tree |
| 2 | gateway + `ChatServer`, rooms of N, open-loop interval I | Against `EchoServer` `multicast` with `group_size` N, the same interval and session count, `--payload-bytes` equal to the chat payload: the difference is the chat logic |
| 3 | gateway + `ChatServer` against the single server, the same chat load | Throughput, latency, CPU of each process |

- The CPU of the gateway, the backend and the clients is recorded separately.
- `dropped_batches` of the gateway and the backend is recorded for every run (6.2).
- Runs alternate old and new, one warm-up run is discarded, 3 runs each.

## 10. Part 2a: order of work

1. wirecore: session linger (6.1) with its tests and documents. Push after approval; CI green.
2. strandwire: the submodule at that commit, wirecore's third-party libraries for the whole tree, both builds.
3. Clients on wirecore, with the new `DummyClient` modes.
4. `ChatLib` + `ChatServer` + `chat_config.proto`, with `chat_test`.
5. The contract test against both servers.
6. Measurement stages 1-3 and the documents of 2a.

## 11. Part 2b (outline)

1. Tag the last commit with the single server `v1.1.0`.
2. Delete `NetworkServer/`, `ServerLib/`, `LogLib/`, `common/`, `ProtoLib/lobby_config.proto`, `smoke_test`,
   `app_test`, and what only they use. The contract test keeps its gateway + `ChatServer` half.
3. Keep `bench/` (the comparison servers) and say in its documents that they are compared with `v1.1.0`.
4. Rewrite `README` and `docs/` for the two-process layout. `docs/protocol.md` keeps the LOBBY messages and links
   wirecore's `docs/protocol.md` for the wire. The single server's measurements stay as results of `v1.1.0`.
5. Delete `tools/publish_public.sh` (no longer used).

Part 2b gets its own short design when 2a is done.

## 12. Left to the builder

- File and class names inside `ChatLib`, beyond `chat_service`.
- How the contract test hosts both servers.
- The `DummyClient` option name for rooms filled in order.
- Whether `chat_test` and the contract test are one executable or two.
