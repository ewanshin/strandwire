# Server start-up

English | [한국어](startup.ko.md)

How `NetworkServer` starts, fails and stops, as sequence diagrams. The phase table and the exit codes are in
`docs/architecture.md`, "NetworkServer".

## Start

```mermaid
sequenceDiagram
    participant M as main()
    participant A as server_app
    participant L as server_log
    participant S as server
    participant IO as shard workers
    participant OS as OS kernel

    M->>M: console::init_utf8_output()
    M->>M: load_config(argc, argv)
    Note right of M: config_error: exit 1

    rect rgba(128, 128, 128, 0.12)
    Note over M,OS: pre_init_instance. On failure: reverse teardown, exit 1
    M->>A: pre_init_instance(config)
    A->>A: phase 1 config: print the config to the console
    A->>L: phase 2 logger: start(log_config)
    L-->>A: logger started
    A-->>M: true
    end

    rect rgba(128, 128, 128, 0.12)
    Note over M,OS: init_instance. On failure: reverse teardown, exit 2
    M->>A: init_instance()
    A->>A: phases 3 connections and 4 assets (none today)
    A->>S: phase 5 listen: construct server
    S->>S: register the LOBBY handlers (a msgid collision throws)
    A->>S: init_instance()
    S->>OS: open, reuse_address, bind, listen
    Note over OS: port held, handshakes queued in the backlog, no byte read
    A-->>M: true
    end

    rect rgba(128, 128, 128, 0.12)
    Note over M,OS: start. On failure: reverse teardown, exit 3
    M->>A: start()
    A->>S: phase 6 serve: start()
    S->>IO: signals_.async_wait(SIGINT, SIGTERM)
    S->>IO: co_spawn(accept_loop)
    S->>IO: one worker thread per shard runs its io_context
    IO->>OS: async_accept, queued connections first
    A-->>M: true, server ready
    end

    M->>M: ESC watcher, then app.wait()
```

- `main()` calls the three lifecycle methods as three statements. Each failure has its own exit code.
- From phase 5 a client can connect. Its bytes wait in the kernel until phase 6 reads them
  (`test_listen_before_start` in `smoke_test`).
- Every phase logs `phase 'X' up (N ms)`. Each method logs `<method> success` when it returns true.

## Failure

The first failing phase stops the sequence. Only the phases that came up go down, in reverse.
Example: phase 5 cannot take the port.

```
fail:listen -> down:listen -> down:assets -> down:connections -> down:logger -> down:config -> exit 2
```

- The fatal line `init_instance failed at phase 'listen' ...` is written while the logger is still up.
- After `down:logger` the lines go to the console with the `[NetworkServer]` prefix.
- `server_app::trace()` records these entries. `app_test` checks them.
- On Windows a busy port does not fail the bind (`docs/architecture.md`, "Server start/stop").

## Stop

```mermaid
sequenceDiagram
    participant M as main()
    participant A as server_app
    participant S as server
    participant IO as shard workers

    alt ESC on the console
        M->>A: stop()
        A->>S: stop()
    else Ctrl+C or SIGTERM
        IO->>S: signal_set completion: stop()
    end
    S->>IO: post to shard 0: close the acceptor, close_all(), release work guards
    IO-->>S: no work left, every shard's run() returns
    S-->>A: wait() returns
    A-->>M: app.wait() returns
    M->>A: exit_instance()
    A->>A: down: serve, listen, assets, connections, logger, config
    Note right of M: exited with code 0
```

## Log of a successful start

Windows, `--ip 127.0.0.1`, a config file with port 18765. The config path is shortened.

```
[NetworkServer] configuration: ip=127.0.0.1 port=18765 threads=32 sid=0.0.11.1 timeout=5000ms backlog=1024 max_sessions=1000 max_room_members=300 log=info config=...\busy.json
[NetworkServer] phase 'config' up (3ms)
[2026-12-09 01:19:56.537][NetworkServer][I][18980]logger started: level=info, console only
[2026-12-09 01:19:56.537][NetworkServer][I][18980]phase 'logger' up (2ms)
[2026-12-09 01:19:56.537][NetworkServer][I][18980]pre_init_instance success
[2026-12-09 01:19:56.537][NetworkServer][I][18980]no connections configured
[2026-12-09 01:19:56.537][NetworkServer][I][18980]phase 'connections' up (0ms)
[2026-12-09 01:19:56.537][NetworkServer][I][18980]no assets configured
[2026-12-09 01:19:56.537][NetworkServer][I][18980]phase 'assets' up (0ms)
[2026-12-09 01:19:56.538][NetworkServer][I][18980]listening on 127.0.0.1:18765, not accepting yet
[2026-12-09 01:19:56.538][NetworkServer][I][18980]phase 'listen' up (1ms)
[2026-12-09 01:19:56.538][NetworkServer][I][18980]init_instance success
[2026-12-09 01:19:56.539][NetworkServer][I][18980]server start: ip=127.0.0.1 port=18765 threads=32 sid=0.0.11.1 timeout=5000ms
[2026-12-09 01:19:56.539][NetworkServer][I][18980]phase 'serve' up (0ms)
[2026-12-09 01:19:56.539][NetworkServer][I][18980]start success: server ready
```

The first two lines come before the logger exists, so they go to the console.
