# Benchmark

English | [한국어](benchmark.ko.md)

Load measurements of `NetworkServer` with `DummyClient`, how to repeat them, and what they do and do not show.
`DummyClient` and its statistics line are in `docs/architecture.md`.

## Method

- Every session chats once per interval; the server broadcasts each line to all sessions, the sender included.
  With N sessions the server sends N² `chat_noti` per interval. That is the offered load.
- Throughput is `chats_received` over the whole run, including the connect and login ramp.
- Latency is the round trip from `chat_req` to the sender's own `chat_noti`. The wire does not change.
- Server and clients run on one machine over loopback. The server's log level is `warn`.
- `--clients K` splits the sessions over K `DummyClient` processes, started 0.25 s apart, with disjoint
  `--first-index` ranges. One process is single-threaded and becomes the bottleneck first.
- The script raises the open file limit to 10240 (macOS defaults to 256, about 250 sessions).
- `--bin` defaults to the Release preset's output (`build/linux-release/bin`, `build/macos-release/bin`). The tables
  below were measured with the Debug presets (see "Environments").

```
tools/bench.sh [--bin <dir>] [--threads "1 2 4 8"] [--sessions "100 300 1000"] [--clients "1"]
               [--duration 20] [--interval-ms 1000] [--repeat 3] [--port 18765]
```

`--interval-ms` takes one value. The 1000-session tables below came from a shell loop:

```
for iv in 10000 5000 3000 2000 1000; do
    bash tools/bench.sh --threads "1 2 4 8" --sessions 1000 --clients 8 --interval-ms $iv
done
```

| Column | Meaning |
|---|---|
| `chats_received/s` | Sum over the client processes; median of the repeats |
| `latency p50 ms` | Median of the processes' p50; median of the repeats |
| `latency p99 ms` | Largest of the processes' p99 (an upper bound of the combined p99); median of the repeats |
| `server CPU %` | Server CPU time / wall time; 100 = one core |
| `client CPU % (max)` | The busiest client process; near 100 means the client is the bottleneck |
| `all logged in` | Every `DummyClient` exited 0 in every repeat |
| `connected` | Fewest sessions still open at the end of any repeat |

## Environments

| Item | macOS | Linux |
|---|---|---|
| Machine | MacBook Pro, Apple M6, 12 cores, 24 GB, on AC power | Intel i9-13900HX laptop |
| OS | macOS 27 | Ubuntu 22.04 on WSL2, 32 logical CPUs, 15 GB |
| Build | CMake preset `macos` (Apple clang 21) | CMake preset `linux` (GCC 11.4) |
| Date | 2026-12-18, 2026-12-19 (1000 sessions) | 2026-12-18 |

Numbers from different environments are not compared with each other.

## Results: macOS, 100 and 300 sessions

1 client process, 20 s per run, 3 runs per cell, interval 1000 ms.

| Threads | Sessions | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU |
|---|---|---|---|---|---|---|
| 1 | 100 | 9,994 | 2.8 ms | 8.8 ms | 19% | 20% |
| 2 | 100 | 9,995 | 3.2 ms | 7.2 ms | 24% | 20% |
| 4 | 100 | 9,990 | 2.9 ms | 5.4 ms | 27% | 19% |
| 8 | 100 | 9,994 | 3.7 ms | 5.9 ms | 41% | 26% |
| 1 | 300 | 89,836 | 3.0 ms | 8.5 ms | 42% | 47% |
| 2 | 300 | 89,875 | 3.4 ms | 8.1 ms | 54% | 46% |
| 4 | 300 | 89,912 | 3.0 ms | 5.6 ms | 77% | 46% |
| 8 | 300 | 89,813 | 3.4 ms | 5.8 ms | 132% | 46% |

All sessions logged in and stayed connected in every cell.

## Results: Linux, 1000 sessions

8 client processes, 20 s per run, 3 runs per cell. The interval sets the offered load.

![Delivered vs offered load at 1000 sessions](benchmark-1000-sessions.svg)

| Offered msg/s | Interval ms | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU | Connected |
|---|---|---|---|---|---|---|---|---|
| 100k | 10000 | 1 | 96,512 | 9.1 ms | 31.2 ms | 60% | 8% | 1000 |
| 100k | 10000 | 2 | 96,146 | 9.1 ms | 23.2 ms | 99% | 9% | 1000 |
| 100k | 10000 | 4 | 96,457 | 12.8 ms | 29.4 ms | 145% | 10% | 1000 |
| 100k | 10000 | 8 | 96,409 | 23.8 ms | 67.4 ms | 211% | 12% | 1000 |
| 200k | 5000 | 1 | 193,058 | 33.8 ms | 104.4 ms | 89% | 14% | 1000 |
| 200k | 5000 | 2 | 192,246 | 9.8 ms | 29.7 ms | 146% | 15% | 1000 |
| 200k | 5000 | 4 | 192,702 | 8.2 ms | 28.2 ms | 216% | 18% | 1000 |
| 200k | 5000 | 8 | 192,830 | 12.4 ms | 49.4 ms | 321% | 23% | 1000 |
| 333k | 3000 | 1 | 42,316 | 35.4 ms | 785.9 ms | 33% | 13% | 149 |
| 333k | 3000 | 2 | 195,771 | 10.1 ms | 756.8 ms | 147% | 18% | 649 |
| 333k | 3000 | 4 | 321,778 | 8.5 ms | 23.5 ms | 286% | 30% | 1000 |
| 333k | 3000 | 8 | 320,571 | 10.4 ms | 34.1 ms | 454% | 38% | 1000 |
| 500k | 2000 | 1 | 63,143 | 14.1 ms | 538.2 ms | 45% | 14% | 272 |
| 500k | 2000 | 2 | 60,694 | 4.5 ms | 510.4 ms | 65% | 16% | 114 |
| 500k | 2000 | 4 | 481,742 | 10.7 ms | 155.4 ms | 337% | 43% | 902 |
| 500k | 2000 | 8 | 481,660 | 15.5 ms | 41.3 ms | 596% | 63% | 1000 |
| 1M | 1000 | 1 | 197,411 | 16.3 ms | 502.9 ms | 91% | 30% | 426 |
| 1M | 1000 | 2 | 147,089 | 5.1 ms | 314.8 ms | 127% | 28% | 351 |
| 1M | 1000 | 4 | 245,202 | 5.8 ms | 245.9 ms | 247% | 42% | 328 |
| 1M | 1000 | 8 | 275,864 | 6.4 ms | 259.1 ms | 428% | 51% | 468 |

Every session logged in in every run. "Connected" below 1000 means the server closed sessions during the run.

For comparison, 1 client process at 100k offered (4 threads): 99,463 msg/s, client CPU 61%, all 1000 connected.

## Results: macOS, 1000 sessions

Same settings as the Linux runs: 8 client processes, 20 s per run, 3 runs per cell.

| Offered msg/s | Interval ms | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU | Connected |
|---|---|---|---|---|---|---|---|---|
| 100k | 10000 | 1 | 96,801 | 8.4 ms | 32.6 ms | 48% | 10% | 1000 |
| 100k | 10000 | 2 | 96,471 | 6.3 ms | 15.4 ms | 63% | 10% | 1000 |
| 100k | 10000 | 4 | 96,578 | 7.0 ms | 15.2 ms | 88% | 10% | 1000 |
| 100k | 10000 | 8 | 96,783 | 8.8 ms | 12.7 ms | 129% | 11% | 1000 |
| 200k | 5000 | 1 | 192,759 | 56.0 ms | 176.1 ms | 75% | 19% | 1000 |
| 200k | 5000 | 2 | 193,343 | 8.2 ms | 29.9 ms | 112% | 20% | 1000 |
| 200k | 5000 | 4 | 193,166 | 6.2 ms | 19.9 ms | 158% | 20% | 1000 |
| 200k | 5000 | 8 | 192,994 | 9.0 ms | 20.9 ms | 246% | 22% | 1000 |
| 333k | 3000 | 1 | 41,540 | 75.1 ms | 806.6 ms | 22% | 9% | 52 |
| 333k | 3000 | 2 | 322,316 | 20.5 ms | 63.5 ms | 160% | 37% | 1000 |
| 333k | 3000 | 4 | 321,582 | 9.4 ms | 45.6 ms | 264% | 40% | 1000 |
| 333k | 3000 | 8 | 321,535 | 10.6 ms | 35.9 ms | 397% | 46% | 1000 |
| 500k | 2000 | 1 | 45,378 | 17.5 ms | 546.8 ms | 38% | 24% | 125 |
| 500k | 2000 | 2 | 109,915 | 5.2 ms | 515.7 ms | 91% | 21% | 147 |
| 500k | 2000 | 4 | 289,678 | 7.3 ms | 514.4 ms | 250% | 45% | 571 |
| 500k | 2000 | 8 | 481,616 | 75.8 ms | 173.8 ms | 459% | 67% | 1000 |
| 1M | 1000 | 1 | 160,187 | 7.3 ms | 359.9 ms | 64% | 32% | 360 |
| 1M | 1000 | 2 | 120,727 | 4.9 ms | 303.5 ms | 81% | 36% | 296 |
| 1M | 1000 | 4 | 89,509 | 4.3 ms | 292.5 ms | 106% | 37% | 249 |
| 1M | 1000 | 8 | 272,024 | 5.0 ms | 263.8 ms | 320% | 50% | 422 |

With 1 thread at 333k and above, and with 2 threads at 1M, some sessions did not log in in at least one run.

## What this shows

- Throughput matches N² while the server keeps up: 10k at 100 sessions, 90k at 300 sessions.
- At 1000 sessions on Linux the server delivered 200k msg/s with any thread count, 333k with 4 or more threads,
  and 500k with 8 threads (4 threads lost sessions in one of three runs).
- At 1000 sessions on macOS the server delivered 200k msg/s with any thread count, 333k with 2 or more threads,
  and 500k with 8 threads only.
- No client process passed 67% CPU in the 1000-session runs, so the clients were not the bottleneck.
- Overload does not degrade gracefully. A session whose send queue reaches 256 frames is closed
  (`send queue overflow`), and delivered msg/s drops below what a lower load achieved. At 1M offered every thread
  count lost more than half the sessions.
- Latency stays in milliseconds where the server keeps up. p99 rises to hundreds of milliseconds just before
  sessions start to drop.

## What this does not show

- **Why the limit is where it is.** At 500k with 8 threads the server used about 6 cores of 32. The bottleneck is
  not identified; profiling is the next step.
- **Comparison with other servers.** None was measured.

## Known issues

- On macOS, several processes connecting at the same instant got `connection reset by peer` for some sessions.
  Cause: the listen queue held only 128 connections (`kern.ipc.somaxconn`) and the server accepts more slowly than
  they arrive, so the kernel reset the overflow. The server now takes `listen_config.backlog` (default 1024).
  With the OS limit raised (`sudo sysctl -w kern.ipc.somaxconn=4096`, until reboot), 8 client processes starting
  together logged in 1000 of 1000 sessions in every run with the default, and with `backlog` 128 about half of
  them did not. A `backlog` above the OS limit makes the server refuse to start (exit code 2), so a stock macOS
  (limit 128) needs a lower `backlog` or a raised limit; a burst of 1000 needs both at 1024 or more.
  `tools/bench.sh` keeps starting the client processes 0.25 s apart, so the tables above do not show this.
  `netstat -s` showed only zero counters on this machine, so the kernel path is inferred, not observed.
