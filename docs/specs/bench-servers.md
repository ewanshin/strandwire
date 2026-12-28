# Comparison servers

English | [한국어](bench-servers.ko.md)

Chat servers in other implementations, measured with the same `DummyClient` and load as `NetworkServer`,
the single server of the tag `v1.1.0`.
Each is written the way that language usually writes a chat server, not tuned to win.
Results are in `docs/benchmark.md`.

## Common behaviour

Each server speaks only what `DummyClient --rooms 0` needs: one room that every session is in, no room messages.
The wire is `docs/protocol.md`.

| Received | Reply |
|---|---|
| HEARTBEAT NOOPREQ / PINGREQ | NOOPRES / PINGRES |
| CONNECT on tunnel 11 (LOBBY) | CONNECT with sid `0.0.11.1`; the session joins the room |
| DATA `chat.login_req` | `chat.login_res{0, player_id}`; ids start at 1 |
| DATA `chat.chat_req` | `chat.chat_res{0}`, then `chat.chat_noti` to every session in the room, the sender included |
| Anything else | Ignored |

- Frames: 4-byte big-endian length, then the body. A length below 2 or above 1 MiB closes the connection.
- protobuf: each language's usual library parses requests and encodes replies. A broadcast encodes once.
- Send queue: at most 256 frames per session; one more closes the connection. `NetworkServer` had the same limit when
  the comparison was measured.
- `TCP_NODELAY` is on, as in `NetworkServer`.
- Read and write buffers are the language's default size (Go `bufio` 4 KiB, Rust `BufReader`/`BufWriter` 8 KiB).
- SIGINT and SIGTERM end the process. `tools/bench.sh` stops servers with SIGINT, and a background job of a script starts with SIGINT ignored, so each server installs its own handler.
- Left out: the 5-second timeout, DISCONNECT, FAILED, config files, logging.

## Servers

| Folder | Language | Shape | Threads | protobuf |
|---|---|---|---|---|
| `bench/asio` | C++20, asio | asio's `chat_server` example: one `io_context` run by N threads, a strand per session, a room under a mutex, one `async_write` per frame | `--threads` | this repository's `chat.pb` |
| `bench/go` | Go | A reader and a writer goroutine per connection; the writer drains a 256-slot channel into a `bufio.Writer` and flushes when the channel is empty | `GOMAXPROCS` = `--threads` | `google.golang.org/protobuf` |
| `bench/rust` | Rust, tokio | A reader and a writer task per connection; the writer drains a 256-slot `mpsc` into a `BufWriter` and flushes when it is empty | multi-thread runtime, `--threads` workers | `prost` |
| `bench/node` | JavaScript, Node.js | `net` server, `socket.write` per frame; a session whose unsent frames exceed 256 is closed | 1 (event loop) | `protobufjs` |

Every server takes `--ip`, `--port` and `--threads`. Node ignores `--threads`.

## Build

Not part of the CMake or Visual Studio builds. Build the Release preset first; the scripts use its
`protoc`, protobuf library and generated `chat.pb`.

| Server | Command | Output |
|---|---|---|
| asio | `bench/asio/build.sh` | `build/linux-release/bench/asio_chat` |
| Go | `bench/go/build.sh` | `build/linux-release/bench/go_chat` |
| Rust | `bench/rust/build.sh` | `build/linux-release/bench/rust_chat` |
| Node | `bench/node/build.sh` (runs `npm ci`) | run with `node bench/node/server.js` |

Toolchains: Go, Rust (`cargo`) and Node.js on PATH. Go and Rust fetch their packages on the first build.

## Measuring

`tools/bench.sh --server <command>` runs a comparison server:

```
tools/bench.sh --sessions 1000 --clients 8 --interval-ms 1000 --rooms 0 --server build/linux-release/bench/go_chat
tools/bench.sh --threads 1 --sessions 1000 --clients 8 --interval-ms 1000 --rooms 0 --server "node bench/node/server.js"
```

- Same machine, same client, same loads as the `NetworkServer` tables.
- To repeat the `NetworkServer` side, check out the tag `v1.1.0` and use its `tools/bench.sh`, which gives the same load
  with one room of everyone: `--rooms 1 --chats-per-room 0 --max-members 1000`.
- Compare at the same thread count. Node runs one thread only.
