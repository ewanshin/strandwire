# Benchmark

English | [한국어](benchmark.ko.md)

First load measurements of `NetworkServer` with `DummyClient`, how to repeat them, and what they do and do not show.
`DummyClient` and its statistics line are in `docs/architecture.md`.

## Method

- Every session chats once per interval; the server broadcasts each line to all sessions, the sender included.
  With N sessions the server sends N² `chat_noti` per interval.
- Throughput is `chats_received` over the whole run, including the connect and login ramp.
- Latency is the round trip from `chat_req` to the sender's own `chat_noti`. The wire does not change.
- Server and client run on one machine over loopback.

```
tools/bench.sh [--bin <dir>] [--threads "1 2 4 8"] [--sessions "100 300 1000"]
               [--duration 20] [--interval-ms 1000] [--repeat 3]
```

Each cell is the median of `--repeat` runs. The server's log level is `warn`.

## Environment

| Item | Value |
|---|---|
| Machine | MacBook Pro, Apple M6, 12 cores, 24 GB, on AC power |
| OS and build | macOS, CMake preset `macos` (Apple clang) |
| Date | 2026-12-16 |

## Results

20 s per run, 3 runs per cell, interval 1000 ms.

| Threads | Sessions | Throughput msg/s | Latency p50 | Latency p99 | All logged in |
|---|---|---|---|---|---|
| 1 | 100 | 9,985 | 2.4 ms | 8.4 ms | yes |
| 2 | 100 | 9,985 | 3.0 ms | 7.2 ms | yes |
| 4 | 100 | 9,974 | 2.0 ms | 4.5 ms | yes |
| 8 | 100 | 9,989 | 2.3 ms | 6.1 ms | yes |
| 1 | 300 | 88,640 | 6.4 ms | 18.2 ms | no |
| 2 | 300 | 89,832 | 5.6 ms | 12.4 ms | yes |
| 4 | 300 | 89,874 | 4.6 ms | 10.4 ms | yes |
| 8 | 300 | 89,857 | 5.5 ms | 17.9 ms | yes |

30 s per run, 3 runs per cell, 1000 sessions, interval 10000 ms (about 100k msg/s offered).

| Threads | Throughput msg/s | Latency p50 | Latency p99 | All logged in |
|---|---|---|---|---|
| 1 | 27,679 | 7.8 ms | 30.0 ms | no |
| 2 | 97,031 | 183.6 ms | 406.2 ms | no |
| 4 | 98,510 | 239.2 ms | 558.4 ms | yes |
| 8 | 98,275 | 233.7 ms | 564.8 ms | yes |

## What this shows

- Throughput matches N² (100 sessions: 10k, 300 sessions: 90k) and does not change with the thread count. The server is
  idle at these loads.
- Latency is a few milliseconds at 100 and 300 sessions.

## What this does not show

- **The server's limit.** At 1000 sessions and a 1000 ms interval the offered load is about 1M msg/s. The single
  threaded `DummyClient` cannot read that fast, so the server closed every session with `send queue overflow` (the
  queue limit is 256). That run is not a server number and is not in the tables.
- **Thread scaling.** Where the server is idle, the thread count makes no difference. Where it would be busy, the
  client saturates first. The 1000-session latencies above (p50 about 235 ms) probably include the client's own
  queueing; this is not verified.
- **Comparison with other servers.** None was measured.

## Known issue

Connecting 1000 sessions at once overflows the listen backlog. macOS caps it at `kern.ipc.somaxconn` (128), and a few
sessions get `connection reset by peer`. This is why some cells say "no" for all logged in. One 300-session cell
with one thread also says "no"; it was not investigated.

## Next

Several `DummyClient` processes (a `--first-index` option so names do not collide), then re-measure thread scaling.
