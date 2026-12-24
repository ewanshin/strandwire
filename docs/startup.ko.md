# 서버 시작

[English](startup.md) | 한국어

`NetworkServer`가 시작하고, 실패하고, 멈추는 과정을 시퀀스 다이어그램으로 보인다. 단계 표와 종료 코드는
`docs/architecture.ko.md`의 "NetworkServer"에 있다.

## 시작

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

- `main()`은 세 생명주기 메서드를 세 문장으로 부른다. 실패마다 자기 종료 코드가 있다.
- 단계 5부터 클라이언트가 연결할 수 있다. 그 바이트는 단계 6이 읽을 때까지 커널에서 기다린다
  (`smoke_test`의 `test_listen_before_start`).
- 모든 단계는 `phase 'X' up (N ms)`를 남긴다. 각 메서드는 true를 돌려줄 때 `<method> success`를 남긴다.

## 실패

처음 실패한 단계에서 순서가 멈춘다. 올라온 단계만 역순으로 내려간다.
예: 단계 5가 포트를 잡지 못한 경우.

```
fail:listen -> down:listen -> down:assets -> down:connections -> down:logger -> down:config -> exit 2
```

- fatal 줄 `init_instance failed at phase 'listen' ...`은 로거가 살아 있을 때 쓴다.
- `down:logger` 뒤의 줄은 `[NetworkServer]` 접두사를 달고 콘솔로 간다.
- `server_app::trace()`가 이 항목을 기록한다. `app_test`가 확인한다.
- Windows에서는 사용 중인 포트에서도 bind가 실패하지 않는다(`docs/architecture.ko.md`, "서버 시작/정지").

## 정지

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

## 정상 시작 로그

Windows, `--ip 127.0.0.1`, 포트 18765를 지정한 설정 파일. 설정 파일 경로는 줄였다.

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

앞의 두 줄은 로거가 생기기 전이라 콘솔로 간다.
