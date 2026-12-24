# Benchmark

English | [한국어](benchmark.ko.md)

Load measurements of `NetworkServer` with `DummyClient`, how to repeat them, and what they do and do not show.
`DummyClient` and its statistics line are in `docs/architecture.md`.

## Method

- Every session chats once per interval; the server sends each line to all members of the sender's room, the
  sender included. With N sessions in one room the server sends N² `chat_noti` per interval. That is the offered
  load.
- The tables before "Results: Linux, chat rooms" were measured before rooms existed, with every session in one
  global chat. `--rooms 1 --chats-per-room 0 --max-members 1000` gives the same load now; the comparison servers
  run with `--rooms 0`.
- Throughput is `chats_received` over the whole run, including the connect and login ramp. So a server that keeps
  up shows about 96% of the offered load.
- Latency is the round trip from `chat_req` to the sender's own `chat_noti`. The wire does not change.
- Server and clients run on one machine over loopback. The server's log level is `warn`.
- `--clients K` splits the sessions over K `DummyClient` processes, started 0.25 s apart, with disjoint
  `--first-index` ranges. One process is single-threaded and becomes the bottleneck first.
- The script raises the open file limit to 10240 (macOS defaults to 256, about 250 sessions).
- `--bin` defaults to the Release preset's output (`build/linux-release/bin`, `build/macos-release/bin`).
- `--server <command>` runs a comparison server instead of `NetworkServer` (`docs/specs/bench-servers.md`).
- The results were measured with a send-queue limit of 256 frames per session. The limit is now 1 MiB or 4096 frames
  (`docs/architecture.md`, "Session lifecycle"). Cells where sessions closed with `send queue overflow` may differ.

```
tools/bench.sh [--bin <dir>] [--threads "1 2 4 8"] [--sessions "100 300 1000"] [--clients "1"]
               [--duration 20] [--interval-ms 1000] [--repeat 3] [--port 18765] [--server <command>]
               [--rooms 10] [--chats-per-room 10] [--max-members 300]
```

`--interval-ms` takes one value. The 1000-session tables below came from shell loops:

```
for iv in 2000 1000 500 333 250; do
    bash tools/bench.sh --threads "1 2 4 8" --sessions 1000 --clients 8 --interval-ms $iv
done
for iv in 200 167 125; do
    bash tools/bench.sh --threads "2 4 8" --sessions 1000 --clients 16 --interval-ms $iv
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
| `server MB` | Server memory: peak since start on Linux (`VmHWM`), current size on macOS |

## Profiling

Profile a RelWithDebInfo build; Release has no symbols.

| Tool | OS | Root | Shows |
|---|---|---|---|
| `perf record -g -e cpu-clock -p <pid>` | Linux | `kernel.perf_event_paranoid` 1 or lower | Where server CPU goes, kernel included |
| `sample <pid> 3` | macOS | no | User stacks of every thread, including threads asleep in a system call |
| `spindump <pid> 3 10` | macOS | yes | Kernel frames and what a blocked thread waits for |
| `netstat -s -p tcp` | macOS | yes | TCP counters (retransmits, drops); without root all are 0 |
| `sysctl net.inet.tcp.reass.overflows` | macOS | no | Out-of-order segments dropped by TCP reassembly |
| `netstat -I lo0 -b` | macOS | no | Loopback packets out and in; the gap is packets lost |
| `netstat -m` | macOS | no | mbufs in use and memory requests denied |

- WSL2 has no hardware PMU, so `perf` needs `-e cpu-clock`. The WSL VM stops when idle and resets
  `kernel.perf_event_paranoid`; set it in the same command line as the run.
- macOS kernel frames are unsymbolicated without Apple's Kernel Debug Kit. SIP blocks dtrace; `spindump` works.
- Compare a counter before and after one run; most are totals since boot.

## Environments

| Item | macOS | Linux |
|---|---|---|
| Machine | MacBook Pro, Apple M6, 12 cores (2 Super, 4 Performance, 6 Efficiency), 24 GB, on AC power | Intel i9-13900HX laptop |
| OS | macOS 27.3 | Ubuntu 22.04 on WSL2, 32 logical CPUs, 15 GB |
| Build | CMake preset `macos-release` (Apple clang 21) | CMake preset `linux-release` (GCC 11.4) |
| Date | 2026-12-24 | 2026-12-24 |

Numbers from different environments are not compared with each other.

## Results: macOS, 100 and 300 sessions

1 client process, 20 s per run, 3 runs per cell, interval 1000 ms.

| Threads | Sessions | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU |
|---|---|---|---|---|---|---|
| 1 | 100 | 9,974 | 1.1 ms | 3.5 ms | 4% | 8% |
| 2 | 100 | 9,989 | 1.1 ms | 4.5 ms | 5% | 8% |
| 4 | 100 | 9,984 | 1.4 ms | 3.7 ms | 7% | 8% |
| 8 | 100 | 9,979 | 1.8 ms | 3.9 ms | 8% | 8% |
| 1 | 300 | 89,787 | 3.9 ms | 13.4 ms | 24% | 41% |
| 2 | 300 | 89,840 | 3.7 ms | 14.4 ms | 32% | 42% |
| 4 | 300 | 89,750 | 3.7 ms | 12.8 ms | 37% | 42% |
| 8 | 300 | 89,747 | 4.9 ms | 13.9 ms | 38% | 40% |

All sessions logged in and stayed connected in every cell.

## Results: Linux, 1000 sessions

8 client processes, 20 s per run, 3 runs per cell. The interval sets the offered load.

![Delivered vs offered load at 1000 sessions](benchmark-1000-sessions.svg)

| Offered msg/s | Interval ms | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU | Connected |
|---|---|---|---|---|---|---|---|---|
| 500k | 2000 | 1 | 482,611 | 1.7 ms | 5.5 ms | 65% | 11% | 1000 |
| 500k | 2000 | 2 | 481,880 | 0.8 ms | 3.7 ms | 86% | 13% | 1000 |
| 500k | 2000 | 4 | 482,490 | 0.6 ms | 2.3 ms | 102% | 17% | 1000 |
| 500k | 2000 | 8 | 481,919 | 0.7 ms | 3.3 ms | 128% | 24% | 1000 |
| 1M | 1000 | 1 | 963,272 | 3.1 ms | 10.4 ms | 81% | 19% | 1000 |
| 1M | 1000 | 2 | 963,456 | 2.5 ms | 6.9 ms | 161% | 28% | 1000 |
| 1M | 1000 | 4 | 963,501 | 1.1 ms | 3.9 ms | 250% | 45% | 1000 |
| 1M | 1000 | 8 | 963,540 | 1.0 ms | 3.0 ms | 342% | 58% | 1000 |
| 2M | 500 | 1 | 1,921,300 | 11.8 ms | 20.5 ms | 98% | 36% | 1000 |
| 2M | 500 | 2 | 1,925,760 | 5.2 ms | 8.8 ms | 170% | 49% | 1000 |
| 2M | 500 | 4 | 1,925,410 | 2.5 ms | 6.2 ms | 314% | 77% | 1000 |
| 2M | 500 | 8 | 1,925,200 | 1.9 ms | 6.7 ms | 561% | 88% | 1000 |
| 3M | 333 | 1 | 2,884,500 | 12.8 ms | 21.6 ms | 98% | 46% | 1000 |
| 3M | 333 | 2 | 2,888,320 | 5.5 ms | 10.0 ms | 193% | 63% | 1000 |
| 3M | 333 | 4 | 2,888,330 | 2.8 ms | 11.0 ms | 371% | 90% | 1000 |
| 3M | 333 | 8 | 2,887,420 | 2.6 ms | 12.2 ms | 579% | 98% | 1000 |
| 4M | 250 | 1 | 3,835,020 | 40.5 ms | 61.6 ms | 88% | 59% | 1000 |
| 4M | 250 | 2 | 3,843,280 | 6.7 ms | 29.3 ms | 195% | 81% | 1000 |
| 4M | 250 | 4 | 3,844,910 | 5.7 ms | 30.8 ms | 380% | 100% | 1000 |
| 4M | 250 | 8 | 3,762,010 | 442.9 ms | 1,244.3 ms | 709% | 105% | 1000 |

Every session logged in and stayed connected in every run.

At 4M the client processes reach 100% CPU, so above it the sessions are split over 16 client processes:

| Offered msg/s | Interval ms | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU | Connected |
|---|---|---|---|---|---|---|---|---|
| 5M | 200 | 2 | 4,638,900 | 10.5 ms | 22.8 ms | 167% | 56% | 1000 |
| 5M | 200 | 4 | 4,638,830 | 4.1 ms | 9.3 ms | 356% | 83% | 1000 |
| 5M | 200 | 8 | 4,640,420 | 3.0 ms | 13.3 ms | 674% | 98% | 1000 |
| 6M | 167 | 2 | 5,551,580 | 20.9 ms | 42.1 ms | 168% | 67% | 1000 |
| 6M | 167 | 4 | 5,553,250 | 5.5 ms | 18.3 ms | 326% | 94% | 1000 |
| 6M | 167 | 8 | 5,447,116 | 364.1 ms | 1,159.6 ms | 691% | 103% | 1000 |
| 8M | 125 | 2 | 2,482,980 | 5.5 ms | 89.8 ms | 109% | 25% | 500 |
| 8M | 125 | 4 | 5,552,030 | 422.6 ms | 1,671.2 ms | 314% | 95% | 613 |
| 8M | 125 | 8 | 5,117,490 | 44.0 ms | 1,539.8 ms | 547% | 102% | 671 |

Every session logged in in every run. "Connected" below 1000 means the server closed sessions during the run.

## Results: macOS, 1000 sessions

Same settings as the Linux runs: 8 client processes, 20 s per run, 3 runs per cell.

| Offered msg/s | Interval ms | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU | Connected |
|---|---|---|---|---|---|---|---|---|
| 500k | 2000 | 1 | 482,102 | 2.3 ms | 13.3 ms | 48% | 21% | 1000 |
| 500k | 2000 | 2 | 482,162 | 2.9 ms | 13.9 ms | 106% | 38% | 1000 |
| 500k | 2000 | 4 | 481,961 | 4.4 ms | 14.2 ms | 268% | 62% | 1000 |
| 500k | 2000 | 8 | 482,556 | 5.4 ms | 20.1 ms | 389% | 62% | 1000 |
| 1M | 1000 | 1 | 930,076 | 695.2 ms | 1,384.8 ms | 91% | 88% | 933 |
| 1M | 1000 | 2 | 323,182 | 439.6 ms | 954.3 ms | 62% | 34% | 500 |
| 1M | 1000 | 4 | 201,538 | 4.4 ms | 752.9 ms | 88% | 30% | 500 |
| 1M | 1000 | 8 | 640,675 | 6.5 ms | 2,079.7 ms | 423% | 65% | 789 |
| 2M | 500 | 1 | 906,233 | 6.0 ms | 1,089.6 ms | 78% | 67% | 646 |
| 2M | 500 | 2 | 187,178 | 323.7 ms | 1,101.7 ms | 28% | 17% | 356 |
| 2M | 500 | 4 | 132,520 | 3.8 ms | 871.7 ms | 34% | 14% | 298 |
| 2M | 500 | 8 | 101,979 | 3.9 ms | 1,365.5 ms | 53% | 11% | 128 |
| 3M | 333 | 1 | 822,104 | 5.4 ms | 857.2 ms | 67% | 57% | 495 |
| 3M | 333 | 2 | 368,468 | 9.8 ms | 1,184.7 ms | 51% | 32% | 608 |
| 3M | 333 | 4 | 133,710 | 251.5 ms | 784.1 ms | 34% | 13% | 3 |
| 3M | 333 | 8 | 292,292 | 2.9 ms | 1,365.4 ms | 168% | 25% | 277 |
| 4M | 250 | 1 | 635,855 | 5.7 ms | 578.7 ms | 33% | 37% | 354 |
| 4M | 250 | 2 | 987,336 | 4.5 ms | 1,397.7 ms | 168% | 88% | 466 |
| 4M | 250 | 4 | 151,414 | 384.3 ms | 949.4 ms | 35% | 13% | 210 |
| 4M | 250 | 8 | 140,238 | 1.8 ms | 672.5 ms | 49% | 19% | 128 |

Some sessions did not log in in at least one run at 1M with 2, 4 and 8 threads, 2M with 4 and 8, 3M with any
thread count, and 4M with 1, 4 and 8.

## Results: Linux, chat rooms

1000 sessions, 8 client processes, 20 s per run, 3 runs per cell, `--chats-per-room 10`. Each session joins a
random room, chats 10 lines one interval apart, leaves and joins another. With K rooms the offered load is about
1000²/K per interval, a little less for the interval spent leaving.

```
bash tools/bench.sh --threads "1 4 8" --sessions 1000 --clients 8 --interval-ms 1000 --rooms 10 --chats-per-room 10
bash tools/bench.sh --threads "1 4 8" --sessions 1000 --clients 8 --interval-ms 100 --rooms 10 --chats-per-room 10
bash tools/bench.sh --threads "1 4 8" --sessions 1000 --clients 8 --interval-ms 100 --rooms 4 --chats-per-room 10
```

| Rooms | Interval ms | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Client CPU | Connected |
|---|---|---|---|---|---|---|---|---|
| 10 | 1000 | 1 | 95,552 | 0.4 ms | 2.4 ms | 36% | 6% | 1000 |
| 10 | 1000 | 4 | 95,633 | 0.3 ms | 1.0 ms | 67% | 8% | 1000 |
| 10 | 1000 | 8 | 95,635 | 0.3 ms | 1.0 ms | 80% | 9% | 1000 |
| 10 | 100 | 1 | 937,529 | 11.1 ms | 14.4 ms | 87% | 24% | 1000 |
| 10 | 100 | 4 | 963,065 | 1.2 ms | 4.6 ms | 336% | 59% | 1000 |
| 10 | 100 | 8 | 967,678 | 0.5 ms | 2.0 ms | 502% | 74% | 1000 |
| 4 | 100 | 1 | 2,299,360 | 16.7 ms | 29.3 ms | 87% | 46% | 1000 |
| 4 | 100 | 4 | 2,377,460 | 3.1 ms | 15.7 ms | 383% | 96% | 1000 |
| 4 | 100 | 8 | 2,380,090 | 2.6 ms | 27.2 ms | 699% | 102% | 1000 |

Every session logged in and stayed connected in every run. 10 rooms hold about 100 members each, 4 rooms about 250.
`room_member_noti` (about 60k per second at 4 rooms, interval 100) is not in the throughput.

The same load as the tables above, one room of everyone (`--rooms 1 --chats-per-room 0 --max-members 1000`),
measured back to back with the build from before rooms at 1M:

| Run | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU |
|---|---|---|---|---|---|
| Global chat (before rooms) | 1 | 963,115 | 2.6 ms | 8.5 ms | 90% |
| One room of 1000 | 1 | 946,716 | 2.4 ms | 9.3 ms | 87% |
| Global chat (before rooms) | 4 | 963,112 | 1.0 ms | 3.1 ms | 221% |
| One room of 1000 | 4 | 947,574 | 0.8 ms | 2.9 ms | 188% |

- Throughput is 1.7% lower because the ramp is longer: each session joins before its first line.
- In the first version the shard's member list was in join order, and 1 thread used 82% of a core in the kernel
  instead of 71% (p50 15.7 ms). On loopback the server pays for waking each client process, and writes in join
  order alternate between processes. The list is now in session id order, which is connection order.

## Comparison with other implementations

Four chat servers written the usual way in other stacks, measured with the same client and loads on the same
machine on the same day (`docs/specs/bench-servers.md`). 1000 sessions, 8 client processes, 20 s per run, 3 runs per
cell. `NetworkServer` was measured again in the same session.

| Server | Shape |
|---|---|
| `NetworkServer` | One `io_context` per thread (shards), up to 64 frames per `writev` |
| Rust tokio | Reader and writer task per connection, `BufWriter`, flush when the queue is empty |
| Go | Reader and writer goroutine per connection, `bufio.Writer`, flush when the channel is empty |
| asio example | asio's `chat_server` shape: one `io_context` for all threads, strand per session, one `async_write` per frame |
| Node.js | One event loop, `socket.write` per frame |

Sessions still connected at the end (fewest over 3 runs; 1000 = all kept):

| Server | Threads | 500k | 1M | 2M | 3M | 4M |
|---|---|---|---|---|---|---|
| `NetworkServer` | 1 | 1000 | 1000 | 1000 | 1000 | 1000 |
| `NetworkServer` | 2 | 1000 | 1000 | 1000 | 1000 | 1000 |
| `NetworkServer` | 4 | 1000 | 1000 | 1000 | 1000 | 1000 |
| `NetworkServer` | 8 | 1000 | 1000 | 1000 | 1000 | 890 |
| Rust tokio | 1 | 1000 | 1000 | 668 | 392 | 378 |
| Rust tokio | 2 | 1000 | 1000 | 1000 | 1000 | 661 |
| Rust tokio | 4 | 1000 | 1000 | 1000 | 1000 | 1000 |
| Rust tokio | 8 | 1000 | 1000 | 1000 | 1000 | 366 |
| Go | 1 | 890 | 560 | 264 | 204 | 290 |
| Go | 2 | 1000 | 1000 | 988 | 950 | 867 |
| Go | 4 | 1000 | 1000 | 1000 | 1000 | 1000 |
| Go | 8 | 1000 | 1000 | 1000 | 1000 | 1000 |
| asio example | 1 | 467 | 339 | 268 | 216 | 158 |
| asio example | 2 | 503 | 471 | 368 | 259 | 277 |
| asio example | 4 | 773 | 541 | 397 | 387 | 278 |
| asio example | 8 | 736 | 247 | 445 | 345 | 274 |
| Node.js | 1 | 1000 | 1000 | 1000 | 1000 | 964 |

At 1M (interval 1000 ms):

| Server | Threads | Throughput msg/s | Latency p50 | Latency p99 | Server CPU | Connected |
|---|---|---|---|---|---|---|
| `NetworkServer` | 1 | 962,718 | 2.6 ms | 8.0 ms | 88% | 1000 |
| `NetworkServer` | 4 | 962,554 | 0.9 ms | 3.4 ms | 222% | 1000 |
| Rust tokio | 1 | 962,324 | 13.7 ms | 60.6 ms | 99% | 1000 |
| Rust tokio | 4 | 962,800 | 0.7 ms | 2.8 ms | 203% | 1000 |
| Go | 1 | 388,367 | 78.4 ms | 563.6 ms | 98% | 560 |
| Go | 4 | 963,176 | 1.3 ms | 5.7 ms | 279% | 1000 |
| asio example | 1 | 164,328 | 20.1 ms | 591.3 ms | 93% | 339 |
| asio example | 4 | 400,712 | 9.8 ms | 287.9 ms | 327% | 541 |
| Node.js | 1 | 464,234 | 1,204.7 ms | 7,508.7 ms | 87% | 1000 |

Server memory over all loads (`VmHWM`):

| `NetworkServer` | Rust tokio | Go | asio example | Node.js |
|---|---|---|---|---|
| 14-18 MB | 21-29 MB | 33-54 MB | 8-13 MB | 138-145 MB |

- One thread separates the servers most. `NetworkServer` kept every session up to 4M, Rust up to 1M. Go and the
  asio example lost sessions at 500k.
- With 4 threads `NetworkServer`, Rust and Go kept every session up to 4M, with p50 near 1 ms at 1M.
- At 4M the client processes reach 100% CPU. The lost sessions there vary between runs: an earlier Rust run with
  64 KiB buffers kept all 1000 at 2, 4 and 8 threads. Those cells do not rank the servers.
- The asio example lost sessions at every load and thread count. One `async_write` per frame and one shared
  `io_context` are what write batching and the shard model replace (`docs/architecture.md`).
- Node.js kept its sessions but fell behind: at 500k p50 was 644 ms and throughput 447,760. The 256-frame rule
  counts frames not yet handed to the kernel, so it did not trigger.
- Go and Rust use their default buffer sizes (4 KiB and 8 KiB per direction). With 64 KiB they used 100-200 MB.

### Where the one-thread gap comes from

Profiled at 1 thread with `perf record -g -e cpu-clock` (kernel stacks need `kernel.perf_event_paranoid=-1`). Send
calls were counted with an `LD_PRELOAD` shim, because `syscw` in `/proc/<pid>/io` does not count `sendmsg` or
`send`. Client wakeups are the voluntary context switches of the `DummyClient` processes.

| Load | Server | Frames per send call | Client wakeups/s | Messages per wakeup | Server CPU in `__wake_up_sync_key` |
|---|---|---|---|---|---|
| 1M | `NetworkServer` | 2.2 | 8,427 | 114 | 10% |
| 1M | Rust tokio | 9.6 | 91,849 | 10.5 | 58% |
| 4M | `NetworkServer` | 12.8 | 2,157 | 1,778 | 3.6% |
| 4M | Rust tokio | 13.7 | 63,626 | 21.5 | 50% |

- Every server spent 70-83% of its CPU in the kernel. User code was 10-22%.
- On loopback the sending thread also runs the receiver's TCP input and wakes the receiving client
  (`tcp_data_queue` → `sock_def_readable` → `__wake_up_sync_key`).
- `NetworkServer` writes to every session of a shard in one flush pass, so a client wakes once and finds many
  sockets ready. tokio's writer tasks write as each one wakes, spread over time, so nearly every `send` wakes a
  sleeping client.
- Rust stayed near 100k `send` calls per second at every load. Its batches grew (9.6 to 13.7 frames), but the
  wakeups kept the cost per call high.
- Node.js made one `write` per frame (476k per second at 1M). Go made one `write` per 3.5 frames, and its user
  time went to the scheduler (`lock2`, `selectgo`, `gopark`). Their client wakeups were not measured.
- This wakeup cost lands on the server only because the clients share its machine. Over a real network the
  receiver's wakeups run on the client machines, so these loopback tables overstate the one-thread gap for Rust.

## What this shows

- Throughput matches N² while the server keeps up: 10k at 100 sessions, 90k at 300 sessions.
- Rooms cost nothing per message: one room of 1000 matches the global chat it replaced. 10 rooms of about 100 at
  1M kept p50 at 1.2 ms with 4 threads.
- On Linux at 1000 sessions the server kept every session up to 4M msg/s with any thread count, and up to 6M with
  16 client processes. At 8M it lost sessions with every thread count.
- One thread carries 4M. Its CPU falls as the load rises (98% at 2M, 88% at 4M): one `writev` carries up to 64
  frames, so a busier flush needs fewer calls per frame.
- More threads lower the latency, not the limit: at 2M, p50 is 11.8 ms with 1 thread and 1.9 ms with 8.
- Where a client process passes 100% CPU (4M and 6M with 8 threads), latency jumps to hundreds of milliseconds.
  The clients, not the server, set those cells.
- On macOS at 1000 sessions the server kept every session at 500k with any thread count. Above that it lost
  sessions with every thread count; 1 thread did best.
- Overload does not degrade gracefully. A session whose send queue fills is closed (`send queue overflow`), and
  delivered msg/s drops below what a lower load achieved.

## What this does not show

- **Where the Linux limit is.** In a `perf` profile (1M, 8 threads, RelWithDebInfo) 77% of server CPU was inside the
  kernel's `writev`. Above 4M the client processes saturate before the server does, so the server's own limit is
  not measured.
- **Which kernel path stalls on macOS.** Kernel frames are unsymbolicated without Apple's Kernel Debug Kit.
- **macOS over a real network.** It needs a gigabit link between two machines.
- **CPU architecture alone.** Linux was measured only on x86 and macOS only on ARM.
- **Other servers tuned for this load.** The comparison servers are written the usual way, not optimised.
- **Other servers on macOS.** The comparison ran on Linux only.
- **The comparison over a real network.** On loopback each server also pays for waking its clients.

## Known issues

- On macOS, more than one server thread loses sessions above 500k on loopback. The limit is in the macOS kernel,
  not in the CPU or the server code. Measure performance on Linux, the deployment target.
  Observations at 1000 sessions, 20 s per run:
  - With 1 thread, macOS ran the server's own code faster than Linux (user CPU 2.0 s and 2.8 s at 1M). It kept
    every session up to 800k and lost 3% to 12% at 1M.
  - More threads cost more kernel CPU for the same messages. At 500k, where every thread count keeps up, 8 threads
    used 8 times the kernel CPU of 1 thread (80 s and 10 s per run).
  - 2 threads: the server ran at 190% CPU and a shard fell behind. Its sessions closed by `send queue overflow` or
    `timeout` with no packet loss.
  - 8 threads, one form: TCP dropped out-of-order segments (`net.inet.tcp.reass.overflows` +74k to +179k per run,
    "received packets dropped due to low memory" in `netstat -s -p tcp`), and the sender retransmitted about 600k
    packets. Turning off `net.inet.tcp.socket_unlocked_on_output` did not stop the drops. 1 and 2 threads dropped
    none.
  - 8 threads, the other form: every shard thread slept inside `sendmsg` on a non-blocking socket, in mbuf
    allocation (`sosend` → `m_gethdr`, spindump), until the clients closed their sockets. The mbuf pool had room
    meanwhile (`netstat -m`).
  - Not the cause: clamping the clients to the `utility` QoS (`taskpolicy -c utility`), 500 or 700 sessions at the
    same msg/s, `net.link.generic.system.rcvq_maxlen` 4096 instead of 256, and the TCP memory limit (RAM / 32; the
    kernel logs no `memacct` transition).
  - The same loads on Linux kept every session.
- On macOS a write sometimes fails with `no_buffer_space` (`ENOBUFS`) under this load. The server retries it after
  10 ms instead of closing the session (`docs/architecture.md`, send-queue rules).
- On macOS, several processes connecting at the same instant got `connection reset by peer` for some sessions.
  Cause: the listen queue held only 128 connections (`kern.ipc.somaxconn`) and the server accepts more slowly than
  they arrive, so the kernel reset the overflow. The server now takes `listen_config.backlog` (default 1024).
  With the OS limit raised (`sudo sysctl -w kern.ipc.somaxconn=4096`, until reboot), 8 client processes starting
  together logged in 1000 of 1000 sessions in every run with the default, and with `backlog` 128 about half of
  them did not. A `backlog` above the OS limit makes the server refuse to start (exit code 2), so a stock macOS
  (limit 128) needs a lower `backlog` or a raised limit; a burst of 1000 needs both at 1024 or more.
  `tools/bench.sh` keeps starting the client processes 0.25 s apart, so the tables above do not show this.
  `netstat -s` without sudo showed only zero counters, so the kernel path is inferred, not observed.
