# Benchmark

English | [한국어](benchmark.ko.md)

Load measurements of `GatewayServer` + `ChatServer` with `DummyClient`, how to repeat them, and what they do and do not
show. `DummyClient` and its statistics line are in `docs/architecture.md`.

- "Results: 1000 sessions in one room" compares the pair with the single server of `v1.1.0` under the same load.
- "Gateway measurements" describes the script and the earlier measurements of the pair.
- "Record of `v1.1.0`" keeps the results of the single server, `NetworkServer`: thread counts, macOS, rooms, and the
  comparison with other implementations.

## Results: 1000 sessions in one room

Every session is in one room and sends one line per interval. Each line goes to all 1000, the sender included, so the
offered load is 1000² messages per interval.

![Delivered vs offered load at 1000 sessions](benchmark-1000-sessions.svg)

| Offered msg/s | Client processes | Server | Delivered msg/s | p50 ms | p99 ms | Server CPU % | Client CPU % (max) | Connected (min) |
|---|---|---|---|---|---|---|---|---|
| 500k | 8 | pair | 463,392 (463,159-464,217) | 0.49 (0.48-0.50) | 1.68 (1.61-1.83) | 102 + 6 | 11 | 1000 |
| 500k | 8 | `v1.1.0` | 463,074 (463,047-463,163) | 0.55 (0.53-0.56) | 1.96 (1.79-2.00) | 104 | 12 | 1000 |
| 1M | 8 | pair | 947,777 (947,752-948,508) | 0.55 (0.53-0.58) | 2.36 (2.23-2.88) | 195 + 9 | 21 | 1000 |
| 1M | 8 | `v1.1.0` | 948,093 (947,713-948,969) | 0.61 (0.54-0.75) | 2.90 (2.48-3.39) | 213 | 23 | 1000 |
| 2M | 8 | pair | 1,913,200 (1,912,410-1,914,460) | 1.04 (1.04-1.14) | 3.19 (3.13-3.53) | 293 + 16 | 33 | 1000 |
| 2M | 8 | `v1.1.0` | 1,914,010 (1,913,690-1,914,790) | 1.86 (1.36-1.90) | 4.20 (4.08-4.50) | 338 | 40 | 1000 |
| 4M | 8 | pair | 3,841,690 (3,839,260-3,843,340) | 2.10 (1.57-2.25) | 4.77 (3.58-5.57) | 358 + 31 | 45 | 1000 |
| 4M | 8 | `v1.1.0` | 3,839,900 (3,839,640-3,841,010) | 2.81 (2.53-2.96) | 5.61 (5.16-6.38) | 371 | 48 | 1000 |
| 6M | 20 | pair | 5,467,690 (5,466,450-5,468,810) | 3.69 (2.88-4.44) | 8.39 (7.60-12.71) | 370 + 42 | 22 | 1000 |
| 6M | 20 | `v1.1.0` | 5,467,210 (5,466,680-5,467,620) | 4.33 (4.32-4.87) | 10.09 (9.08-16.69) | 344 | 22 | 1000 |
| 8M | 20 | pair | 7,303,420 (7,300,320-7,305,880) | 6.08 (5.87-6.51) | 16.48 (15.97-18.57) | 377 + 46 | 22 | 1000 |
| 8M | 20 | `v1.1.0` | 7,307,190 (7,303,920-7,307,570) | 5.95 (4.51-6.35) | 17.20 (15.08-20.12) | 352 | 22 | 1000 |

- "pair" is `GatewayServer` with 4 threads + `ChatServer` with 1 thread: 5 shard threads. Each process
  also has a link thread and a ZeroMQ I/O thread. CPU is of the whole process, written as gateway + `ChatServer`.
- `v1.1.0` is the single server, `NetworkServer`, with 4 threads.
- Each value is the median of 3 runs of 20 s, with the range in brackets. The two servers took turns, and the first run
  of each at every load was discarded.
- "Connected" is the fewest sessions still open at the end of a run. No run of the pair dropped a link batch.

What it shows:

- Up to 8M msg/s both servers kept every session in every run. Their medians of delivered msg/s differ by less than
  0.1 %.
- The pair uses 0.91 to 1.05 times the CPU of the single server up to 4M, and 1.2 times at 6M and 8M.
  "Where the pair's extra CPU goes" explains it.
- The pair's p50 is lower than the single server's at 500k, 2M and 4M. At 1M, 6M and 8M the ranges overlap.
- No measured run had a p99 above 21 ms.
- The clients were not the limit: the busiest process was at 48 % CPU.

What it does not show is in "Gateway: what this does not show".

| Item | Value |
|---|---|
| Date | 2026-12-28 |
| Machine | Intel Core i9-13900HX laptop, 32 logical CPUs |
| OS | Ubuntu 22.04 on WSL2, kernel 6.18 |
| Build | preset `linux-release`, g++ 11.4 |
| Commits | Pair and `DummyClient` `b110327`, single server `v1.1.0`, all with wirecore `809cbf1` |
| Logging | Pair at `info`, single server at `warn` |

To repeat it, with interval and clients 2000/8, 1000/8, 500/8, 250/8, 167/20, 125/20:

```
tools/bench_gateway.sh --mode chat --group-size 1000 --sessions 1000 --clients 8 --threads 4 --backend-threads 1 \
                       --interval-ms 1000 --duration 20
```

The single server, from a checkout of the tag `v1.1.0`:

```
tools/bench.sh --rooms 1 --chats-per-room 0 --max-members 1000 --sessions 1000 --clients 8 --threads 4 \
               --interval-ms 1000 --duration 20
```

- The single server was measured with this version's `DummyClient` too. Copy that checkout's `NetworkServer` and this
  version's `DummyClient` into one folder and give it as `--bin <folder>`.
- `--clients` is 20 above 4M because 8 processes are already at 45 % CPU at 4M. `--group-size` must be a multiple of it.
- Every table below this section was measured with the earlier `DummyClient`. It made two reads per frame and used about
  2 to 4 times the CPU. A client at its limit looks like latency of the server: a p99 of 1.1 s at 4M was that. Do not
  compare the values here with those tables.

### Where the pair's extra CPU goes

The same load, measured per thread. 100 % = one core. Each value is the mean of 3 runs.

| Offered msg/s | Client processes | `v1.1.0`: 4 shard threads | Pair: 4 gateway shard threads | Pair: the 5 other threads | Pair / `v1.1.0` |
|---|---|---|---|---|---|
| 4M | 8 | 409 | 363 | 52 | 1.01 |
| 6M | 20 | 411 | 409 | 88 | 1.21 |
| 8M | 20 | 411 | 409 | 93 | 1.22 |

- From 6M the shard threads, which write to the clients, are full in both servers. The whole difference is the threads
  that only the pair has.
- At 4M those threads already use half a core. The gateway's shard threads use that much less, so the totals match. They
  make about 13 % fewer write calls, which is a likely reason but was not tested alone.

The 5 other threads at 8M:

| Thread | CPU % | Most user time in |
|---|---|---|
| Gateway, link | 26 | `gateway_link::on_batch` (73 %) |
| `ChatServer`, shard | 22 | `backend_shard::send_multicast` (70 %) |
| `ChatServer`, ZeroMQ I/O | 16 | spread out |
| `ChatServer`, link | 16 | spread out |
| Gateway, ZeroMQ I/O | 14 | spread out |

- The two functions write and split the recipient list. A chat line to 1000 recipients takes about 4,096 bytes on the
  link, and 4,000 of them are the list.
- They cost about 26 % of a core, estimated as sample share × user time: about 5 % of the pair's CPU.

Method:

- CPU is user + system time from `/proc/<pid>/task/*/stat` over 6 s, after every client had connected. The table above
  averages whole runs, so its values are lower.
- Build: preset `linux-release` with `-g -fno-omit-frame-pointer`, the commits of the table above. Runs of 14 s.
- Write calls were counted with an `LD_PRELOAD` shim and functions with `perf record -e cpu-clock:u`, in runs of their
  own, one per server and load.

## Gateway measurements

`GatewayServer` with a backend, over wirecore's link (`docs/architecture.md`, "Overview").
They run in 3 stages (`docs/specs/2026-12-27-chat-server-design.md`, section 9).

| Stage | Compares | Measures |
|---|---|---|
| 1 | `GatewayServer` + wirecore's `EchoServer` | The baseline of the two processes |
| 2 | `ChatServer` against `EchoServer --mode multicast` | The cost of the chat logic |
| 3 | `GatewayServer` + `ChatServer` against `NetworkServer` | The cost of the second process |

There is no pass bar. The numbers are recorded.

### `tools/bench_gateway.sh`

It starts the servers and the clients on one Linux machine and connects them over loopback. It prints one Markdown
table row per gateway thread count × session count. The settings and one line per run go to stderr.

```
cmake --preset linux-release && cmake --build --preset linux-release
tools/bench_gateway.sh --mode echo --threads "1 2 4 8" --sessions "1000"
tools/bench_gateway.sh --mode chat --group-size 100 --sessions 3000 --clients 10 --threads 4
tools/bench_gateway.sh --mode chat --rooms 10 --sessions 1000 --clients 8 --threads 4
```

| Option | Default | Meaning |
|---|---|---|
| `--bin <dir>` | `build/linux-release/bin` | Executables |
| `--mode` | `echo` | Load, in the next table |
| `--threads "..."` | `"1 2 4 8"` | Gateway thread counts |
| `--backend-threads` | 4 | Threads of each backend |
| `--echo-servers` | 1 | `EchoServer` processes. The gateway splits sessions over them by anycast. `chat`: 1 only |
| `--sessions "..."` | `"1000"` | Total session counts |
| `--clients` | 8 | `DummyClient` processes that share the sessions |
| `--window` | 1 (`sink`: 0) | DATA in flight per session; 0 = open loop. Not for `chat` |
| `--interval-ms` | 1000 | Send period of the open loop and of chat lines |
| `--payload-bytes` | 32 | DATA payload size. Not for `chat` |
| `--group-size` | 100 | Sessions of one multicast group, or of one room in `chat` |
| `--rooms` | 0 | `chat`: 0 = fixed rooms of `--group-size`; above 0, `DummyClient` `--rooms` (random rooms) |
| `--chats-per-room` | 10 | `chat` with `--rooms`: lines before a session changes rooms |
| `--duration` | 20 | Seconds each client runs |
| `--repeat` | 3 | Runs per row |
| `--port` | 19100 | Gateway port. Backend k (from 1) uses `port+1+k` |
| `--bind-aliases` | 1 | Above 1, client process i connects from `127.0.0.<2 + i % A>` |
| `--shard-hash mixed\|identity` | key not written | `EchoServer` `shard_hash`. `identity` is for measurement only |
| `--gateway-log-level warn\|info` | `info` | Gateway `log.level`. `warn` logs no link stats, so `gateway dropped_batches` is `-` |

| `--mode` | Backend | `DummyClient` `--mode` |
|---|---|---|
| `echo` | `EchoServer` `mode` `echo` | `echo` |
| `sink` | `EchoServer` `mode` `sink` | `echo`, open loop only |
| `multicast` | `EchoServer` `mode` `multicast` | `echo` |
| `idle` | `EchoServer` `mode` `echo` | `idle` |
| `chat` | `ChatServer` | `chat` |

Rooms in `chat`:

- `DummyClient` numbers the rooms of every process from 1. So the script gives each process
  `--room-size group-size / clients`.
- `--group-size` must be a multiple of `--clients`, and each `--sessions` value a multiple of `--group-size`.
- `room.max_members` is `--group-size` for fixed rooms and 300 with `--rooms`.
- It warns when fewer rooms were joined than there are sessions, or when a join was refused as full.

One run:

1. Start the backends and `GatewayServer` with config files in a temporary directory. Backends log at `info`.
2. Wait 1 second. Start the client processes 0.25 seconds apart, each with its own range of `--first-index`.
3. Wait for every client to exit. Read the CPU time and peak memory of the servers from `/proc`.
4. Stop the servers with SIGINT. They write their link stats and `EchoServer` its DATA count.

Each value is the median of the runs of the row. `opened` and `connected` are the minimum, `dropped_batches` the sum.

| Column | Value |
|---|---|
| `msg/s` | Messages the clients received / `--duration` (`chat`: `chat_noti`). `sink`: DATA the backends counted / `--duration` |
| `p50 ms` | Round trip: median of the client processes' p50. `-` in `sink`, `idle`, or with no latency sample |
| `p99 ms` | Largest of the client processes' p99. `-` as for `p50 ms` |
| `gateway CPU %` | CPU time of the gateway / time from the first client start to the last client exit. 100 = one core |
| `backend CPU %` | The same, summed over the backends |
| `client CPU % (max)` | The busiest client process |
| `opened` | Sessions that opened their tunnel (`chat`: that logged in) |
| `connected` | Sessions still connected at the end |
| `gateway MB` | Peak resident memory (`VmHWM`) of the gateway |
| `backend MB` | The same, summed over the backends |
| `gateway dropped_batches` | `dropped_batches` of the gateway's link stats line |
| `backend dropped_batches` | The same, summed over the backends |

- `dropped_batches` 0 alone does not prove that no link send was refused. `connected` must also equal the session
  count. It did in every run recorded here.

- It raises the soft descriptor limit to the hard limit. It stops with the needed value when the hard limit is too
  low, or when the sessions per source address exceed `net.ipv4.ip_local_port_range`.
- With `--bind-aliases` above 1 it warns when client ports in TIME_WAIT could run out.
- It warns when a client opened fewer sessions than asked, or when fewer sessions were connected at the end.
- It stops on an option that the mode does not use.
- A server that does not stop within 30 seconds is killed, and the script fails. That run is discarded.

Limits:

- One client process has one thread. A `client CPU %` near 100 means the client is the limit: raise `--clients`.
- `--duration` includes connecting, so `msg/s` is below the steady rate when the servers keep up. When a server is
  saturated it can be above it, by up to about `0.25*(clients-1)/duration`.
- In `multicast` and `chat`, `msg/s` counts deliveries: one line to a group of N counts N times.

### Gateway: method and environment

| Item | Value |
|---|---|
| Date | 2026-12-27 |
| Commit | strandwire `9cf4888` (servers, clients), `tools/bench_gateway.sh` as in `744a3ae`, wirecore `809cbf1`, preset `linux-release` |
| OS | Ubuntu 22.04.5 LTS on WSL2, kernel 6.18 |
| CPU | Intel Core i9-13900HX: 8 P-cores with 2 threads each, 16 E-cores, 32 logical CPUs |
| Memory | 15.5 GB given to WSL2 |
| Compiler | g++ 11.4 |
| OS limits | `ulimit -n` hard 1048576, `net.core.somaxconn` 4096, `ip_local_port_range` 32768-60999 |

- Gateway and backend logged at `info` in every run here. `NetworkServer` logged at `warn`, as the
  `tools/bench.sh` of the tag `v1.1.0` sets.
- Every run had `dropped_batches` 0 in every process. Every session opened and stayed connected.
- A refused link send closes the LOBBY tunnels, and then `connected` drops. It did not.

### Results: stage 1, baseline

`--sessions 1000 --clients 8 --duration 60 --repeat 3`. Echo: `--mode echo --backend-threads 4`.

| `--window` | threads | msg/s | p50 ms | p99 ms | gateway CPU % | backend CPU % | client CPU % (max) |
|---|---|---|---|---|---|---|---|
| 1 | 1 | 163327 | 6.233 | 8.157 | 109 | 20 | 11 |
| 1 | 2 | 242285 | 4.024 | 8.653 | 218 | 42 | 24 |
| 1 | 4 | 532334 | 1.851 | 3.147 | 431 | 113 | 62 |
| 1 | 8 | 680119 | 1.429 | 2.657 | 751 | 171 | 88 |
| 8 | 1 | 481784 | 16.522 | 24.93 | 110 | 22 | 13 |
| 8 | 2 | 835293 | 9.663 | 12.956 | 215 | 42 | 25 |
| 8 | 4 | 1282800 | 5.873 | 14.139 | 416 | 90 | 61 |
| 8 | 8 | 1871800 | 4.108 | 7.236 | 661 | 144 | 90 |

Multicast: `--mode multicast --window 0 --interval-ms 1000 --backend-threads 1`. One backend shard, so that a group of
300 or 1000 can fill. A full group of N gets N² deliveries per second.

| group | offered msg/s | threads | msg/s | p50 ms | p99 ms | gateway CPU % | backend CPU % | client CPU % (max) |
|---|---|---|---|---|---|---|---|---|
| 100 | 100000 | 1 | 99801 | 0.432 | 1.257 | 30 | 8 | 3 |
| 100 | 100000 | 2 | 99798 | 0.474 | 2.688 | 41 | 10 | 4 |
| 100 | 100000 | 4 | 99809 | 0.412 | 1.025 | 42 | 9 | 4 |
| 100 | 100000 | 8 | 99827 | 0.493 | 1.465 | 66 | 11 | 5 |
| 300 | 280000 | 1 | 278893 | 0.843 | 2.648 | 57 | 7 | 8 |
| 300 | 280000 | 2 | 278927 | 0.569 | 1.419 | 65 | 8 | 8 |
| 300 | 280000 | 4 | 278912 | 0.520 | 1.067 | 72 | 8 | 9 |
| 300 | 280000 | 8 | 278874 | 0.528 | 1.15 | 95 | 9 | 11 |
| 1000 | 1000000 | 1 | 988147 | 2.529 | 9.13 | 90 | 5 | 17 |
| 1000 | 1000000 | 2 | 988110 | 1.819 | 4.709 | 154 | 7 | 23 |
| 1000 | 1000000 | 4 | 988250 | 1.101 | 2.95 | 214 | 10 | 31 |
| 1000 | 1000000 | 8 | 988175 | 1.128 | 2.668 | 305 | 13 | 45 |

Against the earlier record. It was measured on the same machine, with the gateway and `EchoServer` as they were before
their code moved to wirecore.

| Load | threads | earlier msg/s | msg/s above | p50 ms earlier / above |
|---|---|---|---|---|
| echo, window 1 | 1 | 182915 | 163327 | 5.610 / 6.233 |
| echo, window 1 | 4 | 582999 | 532334 | 1.698 / 1.851 |
| echo, window 1 | 8 | 773085 | 680119 | 1.262 / 1.429 |
| echo, window 8 | 4 | 1752200 | 1282800 | 4.593 / 5.873 |
| echo, window 8 | 8 | 2516760 | 1871800 | 3.152 / 4.108 |
| multicast, 1000 | 1 | 988236 | 988147 | 1.899 / 2.529 |

The echo rows are lower than the record. To separate the machine from the code, the older build and this one then
took turns, with the same `DummyClient` and `--duration 30`. One warm-up run of each was discarded. Each value is the
median of 3 runs, with the range in brackets.

| Load | threads | older build msg/s | this build msg/s |
|---|---|---|---|
| echo, window 8 | 4 | 1784010 (1744550-1784990) | 1543380 (1495440-1568160) |
| echo, window 8 | 8 | 1969940 (1835650-2181890) | 1936560 (1830340-2135280) |
| echo, window 1 | 4 | 501571 (473658-537540) | 433749 (400731-514689) |

- At 8 threads the two builds are equal, and both are below the record of 2516760. That part is the machine's state.
- At window 8 and 4 threads the older build repeats the record (1752200). This build is 13 % lower, and the ranges do
  not overlap. Its gateway CPU is the same, so each DATA costs more. It was not profiled.
- At window 1 and 4 threads the median is 14 % lower. The ranges overlap.

These parts of the earlier record were not measured again. They are results of that older build.

| Load | Result |
|---|---|
| `sink`, 1000 to 100000 DATA per second | The servers kept up. At 100000: gateway 113-192 % CPU, backend 98-120 % |
| 2 and 4 `EchoServer` processes, window 1, 8 threads | msg/s 773085, 745793, 613750 with 1, 2, 4 processes |
| `idle`, 100000 connections, 4 gateway threads | 459 MB (4.7 KB per session), gateway 75-80 % CPU, backend 26-32 % |
| `EchoServer` killed with SIGKILL, 10000 sessions | Gateway noticed at +0.060 s; every tunnel closed by +0.102 s |
| `GatewayServer` killed with SIGKILL, 10000 sessions | `EchoServer` dropped every session at +0.945 s |

### Results: stage 2, chat logic cost

3000 sessions, `--clients 10`, `--threads 4` (gateway), `--interval-ms 1000`, `--duration 30`. Rooms of N against
multicast groups of N.

- `ChatServer`: `--mode chat --group-size N`, with `--backend-threads` 1 and 4.
- Baseline: `--mode multicast --window 0 --payload-bytes 64 --group-size N --backend-threads 1`. 64 bytes is about the
  size of one `chat_noti` here. One shard, so that every group fills.
- The three took turns. One warm-up run of each was discarded. Each value is the median of 3 runs, with the range in
  brackets.

| N | offered msg/s | backend | msg/s | p50 ms | p99 ms | gateway CPU % | backend CPU % | client CPU % (max) |
|---|---|---|---|---|---|---|---|---|
| 10 | 30000 | `EchoServer`, 1 | 29918 (29912-29920) | 0.286 (0.246-0.290) | 0.573 (0.573-0.800) | 56 (49-59) | 23 (19-24) | 2 |
| 10 | 30000 | `ChatServer`, 1 | 28827 (28820-28828) | 0.319 (0.296-0.379) | 0.776 (0.655-12.034) | 71 (66-102) | 25 (23-31) | 4 |
| 10 | 30000 | `ChatServer`, 4 | 28834 (28833-28844) | 0.418 (0.412-0.439) | 1.018 (0.944-1.209) | 88 (82-88) | 60 (56-61) | 5 |
| 100 | 300000 | `EchoServer`, 1 | 299177 (298725-299383) | 0.661 (0.573-1.701) | 32.894 (22.334-81.260) | 157 (134-257) | 29 (25-40) | 14 |
| 100 | 300000 | `ChatServer`, 1 | 287649 (279816-287699) | 0.603 (0.548-5.254) | 9.089 (2.127-244.214) | 236 (228-339) | 27 (25-27) | 20 |
| 100 | 300000 | `ChatServer`, 4 | 287802 (287670-287809) | 1.086 (1.024-1.166) | 8.356 (5.693-24.244) | 305 (303-310) | 72 (72-77) | 31 |
| 300 | 900000 | `EchoServer`, 1 | 897919 (897855-897948) | 1.406 (1.079-1.549) | 3.309 (2.553-4.843) | 255 (227-268) | 21 (20-23) | 26 |
| 300 | 900000 | `ChatServer`, 1 | 863555 (863398-863983) | 1.610 (1.097-2.040) | 7.020 (5.009-7.429) | 323 (306-336) | 19 (18-19) | 36 |
| 300 | 900000 | `ChatServer`, 4 | 862898 (862141-863451) | 9.211 (7.256-10.510) | 17.983 (16.515-18.452) | 386 (384-388) | 64 (62-64) | 48 |

- Every side kept up. A chat session starts to talk after login and join, so `chat` shows about 96 % of the offered
  load.
- With 1 thread, `ChatServer` uses as much CPU as `EchoServer` (19-27 % against 21-29 %). The chat logic is not a
  visible cost of the backend.
- The gateway uses 26 to 50 % more CPU behind `ChatServer` with 1 thread. Why was not separated. Two things differ:
  - A room spans all 10 client processes. An `EchoServer` group is filled in arrival order, so mostly by one or two.
  - Every chat line also gets a `chat_res`.
- `ChatServer` with 4 threads costs 2.4 to 3.4 times the backend CPU of 1 thread. A line goes to each shard with
  members, and each of those shards sends its own MULTICAST record. The gateway handles up to 4 records per line.
- At N = 300, 4 threads also raise p50 from 1.6 to 9.2 ms. One thread is enough for this load.
- The N = 100 rows are noisy: p99 ran from 2 to 244 ms between runs.

### Results: stage 3, gateway + `ChatServer` against `NetworkServer`

1000 sessions, 8 client processes, random rooms (`--rooms K --chats-per-room 10`), `--duration 20`.

- `NetworkServer`: `tools/bench.sh --threads T` of the tag `v1.1.0`.
- Gateway pair: `tools/bench_gateway.sh --mode chat --threads T --backend-threads T`.
- The two took turns. One warm-up run of each was discarded. Each value is the median of 3 runs, with the range in
  brackets.
- For the pair, CPU is written as gateway + `ChatServer`.
- At T the pair has 2T server threads (T gateway + T `ChatServer`); the single server has T.

| K | interval ms | T | server | msg/s | p50 ms | p99 ms | server CPU % | client CPU % (max) |
|---|---|---|---|---|---|---|---|---|
| 10 | 1000 | 1 | single | 95707 (95484-95747) | 0.222 (0.219-0.243) | 1.592 (1.379-4.153) | 30 | 5 |
| 10 | 1000 | 1 | pair | 95684 (95662-95720) | 0.271 (0.267-0.275) | 1.537 (1.224-1.965) | 34 + 8 | 4 |
| 10 | 1000 | 4 | single | 95568 (95554-95635) | 0.210 (0.196-0.227) | 0.557 (0.545-0.605) | 54 | 7 |
| 10 | 1000 | 4 | pair | 95708 (95631-95894) | 0.372 (0.368-0.386) | 1.005 (0.876-1.314) | 63 + 19 | 8 |
| 10 | 1000 | 8 | single | 95756 (95396-95978) | 0.231 (0.217-0.232) | 0.744 (0.718-0.827) | 74 | 7 |
| 10 | 1000 | 8 | pair | 95836 (95708-96389) | 0.430 (0.421-0.445) | 1.287 (1.278-1.460) | 100 + 29 | 7 |
| 10 | 100 | 1 | single | 941316 (937599-942532) | 10.681 (10.504-12.159) | 15.897 (15.870-16.108) | 90 | 23 |
| 10 | 100 | 1 | pair | 938177 (935664-938679) | 10.979 (10.713-11.319) | 15.959 (15.011-16.266) | 104 + 8 | 25 |
| 10 | 100 | 4 | single | 967660 (965635-967835) | 0.989 (0.842-1.237) | 3.359 (2.624-3.398) | 370 | 64 |
| 10 | 100 | 4 | pair | 963941 (963452-965781) | 1.978 (1.642-2.160) | 5.087 (4.961-5.824) | 391 + 164 | 72 |
| 10 | 100 | 8 | single | 967850 (967455-968532) | 0.651 (0.593-0.751) | 2.818 (2.308-3.089) | 561 | 84 |
| 10 | 100 | 8 | pair | 964411 (961651-965225) | 1.862 (1.822-2.471) | 4.917 (4.879-6.314) | 644 + 290 | 78 |
| 4 | 100 | 1 | single | 2303438 (2302160-2311810) | 16.665 (14.529-18.282) | 36.773 (28.270-40.670) | 91 | 41 |
| 4 | 100 | 1 | pair | 2286970 (2262410-2302930) | 15.930 (13.593-20.845) | 41.098 (32.154-41.698) | 95 + 7 | 43 |
| 4 | 100 | 4 | single | 2296560 (2130680-2368880) | 5.754 (4.072-6.789) | 171.520 (78.338-383.921) | 360 | 94 |
| 4 | 100 | 4 | pair | 2344830 (1475901-2345250) | 8.096 (4.788-78.442) | 151.644 (55.148-983.155) | 429 + 186 | 102 |
| 4 | 100 | 8 | single | 2373570 (2349830-2394380) | 2.315 (1.611-4.291) | 60.988 (20.742-101.541) | 673 | 103 |
| 4 | 100 | 8 | pair | 1902210 (1831700-2291500) | 40.237 (6.513-44.608) | 302.809 (148.184-335.640) | 767 + 340 | 95 |

- Up to 960k msg/s the pair delivers what the single server delivers.
- The pair costs more CPU: 1.1 to 1.4 times with 1 thread, 1.5 to 1.7 times with 4 or 8 threads.
- Its p50 is higher: 1.0 to 1.2 times with 1 thread, 1.8 to 2.9 times with 4 or 8, at K = 10.
- At K = 4 with 8 threads the pair is behind: 1.90M against 2.37M msg/s, p50 40 ms against 2.3 ms.
  - Gateway 767 % and `ChatServer` 340 %, against 673 % for the single server.
  - The client processes are at about 100 %, and 8 + 8 server threads and 8 clients share the machine. The server's
    own limit is not measured here.
- At K = 4 with 4 or 8 threads the clients are the limit, so those rows vary between runs.
- With `--rooms 4` a room can reach the cap of 300. Two pair runs had joins refused as full (2 and 23).
  Refusals were not counted for the single server: `tools/bench.sh` does not report them.

### Gateway: what this does not show

- A network. Servers and clients share one machine over loopback, under WSL2.
- The limit of the pair. In the heaviest rows of this section the clients are saturated. 1000 sessions in one room
  were measured up to 8M only.
- Where the pair's extra CPU goes in these rows. Only one room of 1000 was profiled ("Where the pair's extra CPU
  goes"), and only its user code, not the kernel.
- Which core a thread ran on. The CPU has P- and E-cores.
- macOS. `bench_gateway.sh` runs on Linux only.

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

## Record of `v1.1.0`: the single server

Results of `NetworkServer`, which later versions do not have. Check out the tag `v1.1.0` to run its commands. The
`tools/bench.sh` of this version runs only the comparison servers of `bench/`. "The server" below is `NetworkServer`, and
its configuration keys are those of `v1.1.0`.

### Method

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
  (`docs/architecture.md`, "Overload"). Cells where sessions closed with `send queue overflow` may differ.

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

### Environments

| Item | macOS | Linux |
|---|---|---|
| Machine | MacBook Pro, Apple M6, 12 cores (2 Super, 4 Performance, 6 Efficiency), 24 GB, on AC power | Intel i9-13900HX laptop |
| OS | macOS 27.3 | Ubuntu 22.04 on WSL2, 32 logical CPUs, 15 GB |
| Build | CMake preset `macos-release` (Apple clang 21) | CMake preset `linux-release` (GCC 11.4) |
| Date | 2026-12-24 | 2026-12-24 |

Numbers from different environments are not compared with each other.

### Results: macOS, 100 and 300 sessions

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

### Results: Linux, 1000 sessions

8 client processes, 20 s per run, 3 runs per cell. The interval sets the offered load.

![Delivered vs offered load at 1000 sessions](benchmark-1000-sessions-v1.1.0.svg)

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

### Results: macOS, 1000 sessions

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

### Results: Linux, chat rooms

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

### Comparison with other implementations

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

#### Where the one-thread gap comes from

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

### What this shows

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

### What this does not show

- **Where the Linux limit is.** In a `perf` profile (1M, 8 threads, RelWithDebInfo) 77% of server CPU was inside the
  kernel's `writev`. Above 4M the client processes saturate before the server does, so the server's own limit is
  not measured.
- **Which kernel path stalls on macOS.** Kernel frames are unsymbolicated without Apple's Kernel Debug Kit.
- **macOS over a real network.** It needs a gigabit link between two machines.
- **CPU architecture alone.** Linux was measured only on x86 and macOS only on ARM.
- **Other servers tuned for this load.** The comparison servers are written the usual way, not optimised.
- **Other servers on macOS.** The comparison ran on Linux only.
- **The comparison over a real network.** On loopback each server also pays for waking its clients.

### Known issues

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
  10 ms instead of closing the session (`docs/architecture.md` of the tag `v1.1.0`, send-queue rules).
- On macOS, several processes connecting at the same instant got `connection reset by peer` for some sessions.
  Cause: the listen queue held only 128 connections (`kern.ipc.somaxconn`) and the server accepts more slowly than
  they arrive, so the kernel reset the overflow. The server now takes `listen_config.backlog` (default 1024).
  With the OS limit raised (`sudo sysctl -w kern.ipc.somaxconn=4096`, until reboot), 8 client processes starting
  together logged in 1000 of 1000 sessions in every run with the default, and with `backlog` 128 about half of
  them did not. A `backlog` above the OS limit makes the server refuse to start (exit code 2), so a stock macOS
  (limit 128) needs a lower `backlog` or a raised limit; a burst of 1000 needs both at 1024 or more.
  `tools/bench.sh` keeps starting the client processes 0.25 s apart, so the tables above do not show this.
  `netstat -s` without sudo showed only zero counters, so the kernel path is inferred, not observed.
