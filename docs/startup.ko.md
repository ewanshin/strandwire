# 서버 시작

[English](startup.md) | 한국어

`GatewayServer`와 `ChatServer`가 시작하고, 실패하고, 멈추는 과정을 시퀀스 다이어그램과 실제 로그로 보인다. 명령은
`docs/build.ko.md`에 있다.

두 서버의 `main()`은 같다. 생명주기 메서드 셋을 부르고, 실패마다 종료 코드가 다르다.

| 메서드 | `ChatServer` (`backend_app`) | `GatewayServer` (`gateway_app`) | 실패하면 |
|---|---|---|---|
| `pre_init_instance` | 명령줄과 파일을 읽고 로거를 시작한다 | 같다 | 종료 코드 1 |
| `init_instance` | 샤드와 그 `chat_service`를 만들고 link 포트를 bind한다 | 클라이언트 포트를 bind하고 listen한다 | 종료 코드 2 |
| `start` | 시그널 처리, 샤드 스레드, link 스레드 | 시그널 처리, 샤드 스레드, link 스레드, accept | 종료 코드 3 |
| `stop`, `exit_instance` | 스레드를 join하고 소켓을 닫고 로거를 멈춘다 | 같다 | Ctrl+C, SIGINT, SIGTERM 뒤에는 종료 코드 0 |

## 시작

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

- 두 서버의 순서는 상관없다. gateway는 `ChatServer`에 닿을 때까지 계속 시도한다.
- `init_instance`와 `start` 사이에 연결한 클라이언트는 `start`가 돈 뒤 서비스를 받는다(`load_test`의
  `test_connect_before_start`).

`ChatServer`:

```
[2026-12-28 11:44:15.011][ChatServer][I][24726]configuration: sid=0.0.11.1 bind=tcp://127.0.0.1:19200 threads=4 session_timeout=15000ms linger=30000ms ping_interval=1000ms dead_after=5000ms sndhwm=10000 io_threads=1 config=ChatServer/chat_config.example.json
[2026-12-28 11:44:15.011][ChatServer][I][24726][link 0.0.11.1] ROUTER bound at tcp://127.0.0.1:19200
[2026-12-28 11:44:15.012][ChatServer][I][24726]link bound on port 19200
[2026-12-28 11:44:15.012][ChatServer][I][24726][backend] started 4 shards
[2026-12-28 11:44:15.012][ChatServer][I][24726]started
[2026-12-28 11:44:15.518][ChatServer][I][24735][link 0.0.11.1] peer 0.0.2.1 up (connection 1)
```

0.5초 뒤에 띄운 `GatewayServer`:

```
[2026-12-28 11:44:15.517][GatewayServer][I][24736]configuration: sid=0.0.2.1 listen=127.0.0.1:10000 threads=4 backlog=128 max_sessions=150 session_timeout=5000ms ping_interval=1000ms dead_after=5000ms sndhwm=10000 io_threads=1 backends=[0.0.11.1 tcp://127.0.0.1:19200] config=ChatServer/gateway_config.example.json
[2026-12-28 11:44:15.517][GatewayServer][I][24736][gateway] listening on 127.0.0.1:10000, not accepting yet
[2026-12-28 11:44:15.518][GatewayServer][I][24736][link 0.0.2.1] DEALER to 0.0.11.1 at tcp://127.0.0.1:19200
[2026-12-28 11:44:15.518][GatewayServer][I][24736][gateway] start: ip=127.0.0.1 port=10000 threads=4 sid=0.0.2.1 backends=1 timeout=5000ms
[2026-12-28 11:44:15.518][GatewayServer][I][24736]started
[2026-12-28 11:44:15.518][GatewayServer][I][24741][link 0.0.2.1] peer 0.0.11.1 up (connection 1)
[2026-12-28 11:44:15.518][GatewayServer][I][24741][gateway] backend 0.0.11.1 up
```

## `ChatServer`가 없을 때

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

- gateway는 `ChatServer` 없이도 시작하고 클라이언트를 받는다. 터널을 여는 클라이언트는 곧바로 FAILED를 받는다.
- `ChatServer`가 멈추면 gateway는 그 터널들을 닫고 TCP 연결은 유지한다. `ChatServer`가 돌아오면 클라이언트는 터널을 열고
  다시 로그인할 수 있다. `NetworkClient`는 그러지 않고 연결을 끊는다.
- gateway는 다시 띄울 필요가 없다. `ChatServer`는 세션과 방을 메모리에 두므로 다시 띄우면 사라진다.

뒷단이 없을 때의 클라이언트, `ChatServer`가 뜰 때, 멈출 때의 gateway 로그:

```
[2026-12-28 11:44:01.995][GatewayServer][W][24682][session 1] no backend for tunnel 11 sid 0.0.11.0
[2026-12-28 11:44:04.528][GatewayServer][I][24681][link 0.0.2.1] peer 0.0.11.1 up (connection 1)
[2026-12-28 11:44:04.528][GatewayServer][I][24681][gateway] backend 0.0.11.1 up
[2026-12-28 11:44:11.998][GatewayServer][W][24681][link 0.0.2.1] peer 0.0.11.1 down: PING refused: queue full or not connected, Resource temporarily unavailable (11)
[2026-12-28 11:44:11.998][GatewayServer][W][24681][gateway] backend 0.0.11.1 down
[2026-12-28 11:44:11.998][GatewayServer][I][24684][session 33554433] tunnel 11 closed by 0.0.11.1: backend down
[2026-12-28 11:44:11.998][GatewayServer][I][24681][link 0.0.2.1] reconnecting to 0.0.11.1 at tcp://127.0.0.1:19200
```

## 실패

실패한 메서드는 이유를 남기고, 올라온 것을 해체한 뒤, 프로세스가 그 메서드의 코드로 끝난다.

설정 오류는 종료 코드 1이다. 로거가 아직 돌지 않으므로 콘솔에 찍고, 그 뒤에 usage가 나온다:

```
[ChatServer] invalid configuration:
  room.max_members: must be 1 or more
  bind_port: required, 1..65535, got 70000
```

철자가 틀린 키도 오류다:

```
[ChatServer] config file 'typo.json': INVALID_ARGUMENT:bind_prot: Cannot find field.
```

이미 쓰이는 포트는 모든 OS에서 종료 코드 2다:

```
[2026-12-28 11:44:17.023][GatewayServer][C][24747]init_instance failed: address in use (asio.system:98)
[GatewayServer] exited with code 2
```

```
[2026-12-28 11:44:17.030][ChatServer][C][24749]init_instance failed: [link 0.0.11.1] bind tcp://127.0.0.1:19200: Address already in use (98)
[ChatServer] exited with code 2
```

## 정지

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

`ChatServer`. 샤드 1~3의 줄은 뺐다:

```
[2026-12-28 11:44:17.039][ChatServer][I][24726]signal 2: stopping
[2026-12-28 11:44:17.039][ChatServer][I][24726][backend] shards stopped
[2026-12-28 11:44:17.039][ChatServer][I][24726][link 0.0.11.1] stats wakes=8 inproc_batches=0 dropped_batches=0 sent_messages=0 sent_bytes=0 received_messages=0 received_bytes=0
[2026-12-28 11:44:17.039][ChatServer][I][24726][backend] link stats records_in=0 shard_posts=0
[2026-12-28 11:44:17.039][ChatServer][I][24726][backend] shard 0 stats batches_in=0 records_in=0 flushes=0 batches_out=0 records_out=0
[2026-12-28 11:44:17.039][ChatServer][I][24726]stopped
[ChatServer] exited with code 0
```

로그는 Linux, 프리셋 `linux-release`, 두 예제 설정으로 남긴 것이다. `typo.json`의 경로는 줄였다.
