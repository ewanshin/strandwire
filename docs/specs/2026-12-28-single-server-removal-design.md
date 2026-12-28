# Single server removal design

English | [한국어](2026-12-28-single-server-removal-design.ko.md)

- Written: 2026-12-28
- Scope: stage 2b of the move to wirecore. The outline is in `docs/specs/2026-12-27-chat-server-design.md`, section 11.

## 1. Intent

strandwire is a public showcase. After 2a it holds the same chat service twice: the single server and gateway +
`ChatServer`. 2b removes the single server, so the repository reads as one chat service on wirecore.

## 2. Goals, non-goals, anti-goals

Goals:

- strandwire's only server code is `ChatLib` and `ChatServer`.
- Behaviour that only the single server's tests checked is checked on gateway + `ChatServer` too.
- The performance numbers in the README are measured with the code in the repository.
- The documents describe only today's two-process structure. Records of the single server are marked as results of
  `v1.1.0`.

Non-goals:

- New chat features, several `ChatServer`s, wire changes.
- wirecore changes. If a new test finds a bug in the gateway, stop and decide with the user.

Anti-goals:

- A commit with a gap in the tests. Port first, then delete.
- Numbers in the README that the checked-out code cannot reproduce.

## 3. Approaches

| Approach | What | Trade-off |
|---|---|---|
| A. In steps (chosen) | Port the tests, tag, delete, measure, rewrite the documents. | A problem points at its step. Several commits and checks. |
| B. All at once | Deletion and documents in one commit. | Never out of step. Thousands of lines, hard to review. |
| C. Move to `bench/` | Keep the single server for comparison. | Compare at any time. Duplicate code to maintain, against the intent. |

The user chose A. Steps 4-7 are pushed together, so documents that lag behind the deletion are never public.

## 4. Order of work

1. Port the tests (section 5). Check on the three platforms.
2. Push and see CI green (after approval).
3. Tag that commit `v1.1.0` and push only the tag (after approval). It is the last version with the single server.
4. Delete the single server (section 6). Check with both build systems and on the three platforms.
5. Measure (section 7).
6. Rewrite the documents (section 8).
7. Push and see CI green (after approval).

## 5. Ported tests

A new test executable, `load_test` (`tests/load_test.cpp`). It runs gateway + `ChatServer`'s backend in one process
with `tests/chat_host.h`.

| Test in `smoke_test` | What it checks on gateway + `ChatServer` |
|---|---|
| `test_send_queue_overflow` | A client that does not read is closed. Another client in the same room stays connected and gets every answer |
| `test_broadcast_load` | 40 clients send 25 lines each at once. Everyone receives 1000 lines, in order per sender |
| `test_close_during_write` | Closing a session while its answer is being sent, raced 100 times, does not crash |
| `test_fuzz_frames` | A connection that sends random frames gets an answer or is closed. A normal client chats afterwards |
| `test_max_sessions_enforced` | A connection above the limit is closed at once. The ones inside the limit stay |
| `test_backlog_above_os_limit` | A `backlog` above the OS limit is refused before the port is taken. Runs the gateway alone |
| `test_max_sessions_above_file_limit` | A `max_sessions` that the open-files limit cannot hold is refused before the port is taken. Runs the gateway alone |

- `chat_host` gets an option for the gateway's `max_sessions`.
- The rest of `smoke_test` and `app_test` can go. `contract_gateway_test` and `chat_test` check rooms and LOBBY
  messages; wirecore's tests check configuration and start-up phases. Before the deletion, confirm it with a table
  that names the counterpart of each test.
- `load_test` runs 50 times on Windows and on Linux, to find intermittent failures.

## 6. What goes and what stays

| Item | Action |
|---|---|
| `NetworkServer/`, `ServerLib/`, `LogLib/`, `common/` | Delete |
| `ProtoLib/lobby_config.proto` | Delete |
| `smoke_test`, `app_test`, `contract_single_test`, `tests/test_support.h` | Delete |
| `wire_test` | Move onto `wirecore::lpn` and shrink. It checks only the byte examples and msgid values of the `chat` messages that stay in `docs/protocol.md`. wirecore's `wire_test` checks the wire itself |
| `contract_gateway_test`, `chat_test`, `dummy_client_test` | Keep |
| `bench/` | Keep. It is the record of the comparison with `v1.1.0` |
| `tools/bench.sh` | Keep. It runs the servers of `bench/`. `--server` becomes required and `--max-members` goes |
| `tools/publish_public.sh` | Delete. It is no longer used |

- The VS solution loses 6 projects and gains `load_test`: 10 of strandwire, 9 of wirecore.
- There are 6 CTest tests: `wire_test`, `dummy_client_test`, `chat_test`, `load_test`, `contract_gateway_test`,
  `check_vs_sync`.

## 7. Measurement

On WSL2 `linux-release`, for the README's new table.

- Load: 1000 sessions, all in one room. Offered 500k, 1M, 2M, 4M, 6M and 8M msg/s.
- The new pair: 4 gateway threads, 1 `ChatServer` thread. The table says that this is 5 server threads.
- The single server: the build of `v1.1.0`, 4 threads. Run alternately on the same machine on the same day.
- Client processes: 8 up to 4M, 20 above it, the same for both servers. `bench_gateway.sh` needs a room size that is a
  multiple of the client count, so 16 is not possible.
- Each drops one warm-up run and records the median and range of 3.
- Every run records `connected` and `dropped_batches`.
- The result goes in as it is, even if it is lower than the single server's.

## 8. Documents

| Document | Action |
|---|---|
| `README` | Rewrite for the two processes: structure diagram, design highlights, new performance table and chart, layout, running. Say what wirecore is and where it is |
| `docs/architecture` | Drop the single server's sections and describe `ChatLib`, `ChatServer`, the clients and the tests. Link wirecore's documents for the gateway and the backend framework |
| `docs/protocol` | Keep the LOBBY messages, error codes, flow and `chat` byte examples. Link wirecore's `docs/protocol.md` for the wire |
| `docs/startup` | Rewrite as start, failure and stop of the two processes, with a real log |
| `docs/build` | Drop the deleted targets and commands. Add the warnings of the Linux Release build |
| `docs/benchmark` | Put the results of section 7 first. Group the single server's results as the record of `v1.1.0` |
| `docs/specs/` | `bench-servers` says that `NetworkServer` is the server of `v1.1.0`. The other specs are records and stay as they are |
| `docs/send-path` | The user is refining it. 2b does not edit it |

## 9. Decided by the builder

- The new tests are their own `load_test`, not part of `chat_test`, so the slow ones run apart from the functional ones.
- The CMake target `netsys_options` becomes `strandwire_options`. It is the only place where the old name would remain.
- When 2b is done, propose the tag `v2.0.0`, because the server executable and its configuration file change.
