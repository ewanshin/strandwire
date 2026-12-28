# Server start-up

English | [한국어](startup.ko.md)

How `GatewayServer` and `ChatServer` start, fail and stop, as sequence diagrams, with real logs. The commands are in
`docs/build.md`.

Both servers have the same `main()`: three lifecycle methods, each with its own exit code.

| Method | `ChatServer` (`backend_app`) | `GatewayServer` (`gateway_app`) | On failure |
|---|---|---|---|
| `pre_init_instance` | Read the command line and the file, start the logger | The same | exit 1 |
| `init_instance` | Make the shards and their `chat_service`, bind the link port | Bind and listen on the client port | exit 2 |
| `start` | Signal handler, shard threads, link thread | Signal handler, shard threads, link thread, accept | exit 3 |
| `stop`, `exit_instance` | Join the threads, close the sockets, stop the logger | The same | exit 0 after Ctrl+C, SIGINT or SIGTERM |

## Start

```mermaid
sequenceDiagram
    participant C as Client
    participant G as GatewayServer
    participant S as ChatServer

    S->>S: pre_init_instance: config, logger
    S->>S: init_instance: shards, bind the link port
    S->>S: start: shard threads, link thread
    G->>G: pre_init_instance: config, logger
    G->>G: init_instance: listen on the client port
    Note over C,G: a client can connect, its bytes wait in the kernel
    G->>G: start: threads, accept
    G->>S: link connection
    Note over G,S: both log the peer as up
    C->>G: CONNECT for the LOBBY tunnel
    G->>S: open
    S-->>G: opened
    G-->>C: the tunnel is open
    C->>S: login_req, through the gateway
```

- The order of the two servers does not matter. The gateway keeps trying to reach `ChatServer`.
- A client that connects between `init_instance` and `start` is served once `start` ran (`test_connect_before_start` in
  `load_test`).

`ChatServer`:

```
[2026-12-28 11:44:15.011][ChatServer][I][24726]configuration: sid=0.0.11.1 bind=tcp://127.0.0.1:19200 threads=4 session_timeout=15000ms linger=30000ms ping_interval=1000ms dead_after=5000ms sndhwm=10000 io_threads=1 config=ChatServer/chat_config.example.json
[2026-12-28 11:44:15.011][ChatServer][I][24726][link 0.0.11.1] ROUTER bound at tcp://127.0.0.1:19200
[2026-12-28 11:44:15.012][ChatServer][I][24726]link bound on port 19200
[2026-12-28 11:44:15.012][ChatServer][I][24726][backend] started 4 shards
[2026-12-28 11:44:15.012][ChatServer][I][24726]started
[2026-12-28 11:44:15.518][ChatServer][I][24735][link 0.0.11.1] peer 0.0.2.1 up (connection 1)
```

`GatewayServer`, started half a second later:

```
[2026-12-28 11:44:15.517][GatewayServer][I][24736]configuration: sid=0.0.2.1 listen=127.0.0.1:10000 threads=4 backlog=128 max_sessions=150 session_timeout=5000ms ping_interval=1000ms dead_after=5000ms sndhwm=10000 io_threads=1 backends=[0.0.11.1 tcp://127.0.0.1:19200] config=ChatServer/gateway_config.example.json
[2026-12-28 11:44:15.517][GatewayServer][I][24736][gateway] listening on 127.0.0.1:10000, not accepting yet
[2026-12-28 11:44:15.518][GatewayServer][I][24736][link 0.0.2.1] DEALER to 0.0.11.1 at tcp://127.0.0.1:19200
[2026-12-28 11:44:15.518][GatewayServer][I][24736][gateway] start: ip=127.0.0.1 port=10000 threads=4 sid=0.0.2.1 backends=1 timeout=5000ms
[2026-12-28 11:44:15.518][GatewayServer][I][24736]started
[2026-12-28 11:44:15.518][GatewayServer][I][24741][link 0.0.2.1] peer 0.0.11.1 up (connection 1)
[2026-12-28 11:44:15.518][GatewayServer][I][24741][gateway] backend 0.0.11.1 up
```

## Without `ChatServer`

```mermaid
sequenceDiagram
    participant C as Client
    participant G as GatewayServer
    participant S as ChatServer

    C->>G: CONNECT for the LOBBY tunnel
    G-->>C: FAILED, at once
    Note over G,S: ChatServer starts, the link comes up
    C->>G: CONNECT for the LOBBY tunnel
    G->>S: open
    S-->>G: opened
    G-->>C: the tunnel is open
    Note over S: ChatServer stops
    G-->>C: DISCONNECT for the LOBBY tunnel
    Note over C,G: the TCP connection stays open on the gateway's side
```

- The gateway starts and accepts clients without `ChatServer`. A client that opens the tunnel gets FAILED at once.
- When `ChatServer` stops, the gateway closes its tunnels and keeps the TCP connections. The client may open the tunnel
  and log in again once `ChatServer` is back. `NetworkClient` disconnects instead.
- The gateway needs no restart. `ChatServer` keeps sessions and rooms in memory, so its restart loses them.

The gateway's log of a client without a backend, of `ChatServer` coming up, and of its stop:

```
[2026-12-28 11:44:01.995][GatewayServer][W][24682][session 1] no backend for tunnel 11 sid 0.0.11.0
[2026-12-28 11:44:04.528][GatewayServer][I][24681][link 0.0.2.1] peer 0.0.11.1 up (connection 1)
[2026-12-28 11:44:04.528][GatewayServer][I][24681][gateway] backend 0.0.11.1 up
[2026-12-28 11:44:11.998][GatewayServer][W][24681][link 0.0.2.1] peer 0.0.11.1 down: PING refused: queue full or not connected, Resource temporarily unavailable (11)
[2026-12-28 11:44:11.998][GatewayServer][W][24681][gateway] backend 0.0.11.1 down
[2026-12-28 11:44:11.998][GatewayServer][I][24684][session 33554433] tunnel 11 closed by 0.0.11.1: backend down
[2026-12-28 11:44:11.998][GatewayServer][I][24681][link 0.0.2.1] reconnecting to 0.0.11.1 at tcp://127.0.0.1:19200
```

## Failure

A method that fails says why, what came up is torn down, and the process exits with that method's code.

A configuration error, exit 1. The logger does not run yet, so the lines go to the console, followed by the usage text:

```
[ChatServer] invalid configuration:
  room.max_members: must be 1 or more
  bind_port: required, 1..65535, got 70000
```

A misspelled key is an error too:

```
[ChatServer] config file 'typo.json': INVALID_ARGUMENT:bind_prot: Cannot find field.
```

A port in use, exit 2, on every OS:

```
[2026-12-28 11:44:17.023][GatewayServer][C][24747]init_instance failed: address in use (asio.system:98)
[GatewayServer] exited with code 2
```

```
[2026-12-28 11:44:17.030][ChatServer][C][24749]init_instance failed: [link 0.0.11.1] bind tcp://127.0.0.1:19200: Address already in use (98)
[ChatServer] exited with code 2
```

## Stop

```mermaid
sequenceDiagram
    participant O as OS
    participant M as main()
    participant A as backend_app / gateway_app

    O->>A: Ctrl+C, SIGINT or SIGTERM
    A-->>M: wait() returns
    M->>A: stop(): close, join the threads, log the totals
    M->>A: exit_instance(): sockets, then the logger
    Note right of M: exited with code 0
```

`ChatServer`, with the lines of shards 1 to 3 left out:

```
[2026-12-28 11:44:17.039][ChatServer][I][24726]signal 2: stopping
[2026-12-28 11:44:17.039][ChatServer][I][24726][backend] shards stopped
[2026-12-28 11:44:17.039][ChatServer][I][24726][link 0.0.11.1] stats wakes=8 inproc_batches=0 dropped_batches=0 sent_messages=0 sent_bytes=0 received_messages=0 received_bytes=0
[2026-12-28 11:44:17.039][ChatServer][I][24726][backend] link stats records_in=0 shard_posts=0
[2026-12-28 11:44:17.039][ChatServer][I][24726][backend] shard 0 stats batches_in=0 records_in=0 flushes=0 batches_out=0 records_out=0
[2026-12-28 11:44:17.039][ChatServer][I][24726]stopped
[ChatServer] exited with code 0
```

The logs are from Linux, preset `linux-release`, with the two example configs. The path of `typo.json` is shortened.
