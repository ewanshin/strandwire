# 비교 서버

[English](bench-servers.md) | 한국어

다른 구현으로 만든 채팅 서버. 태그 `v1.1.0`의 단일 서버인 `NetworkServer`와 같은 `DummyClient`, 같은 부하로 잰다.
각 서버는 그 언어가 채팅 서버를 흔히 쓰는 방식으로 쓰며, 이기려고 다듬지 않는다.
결과는 `docs/benchmark.ko.md`에 있다.

## 공통 동작

각 서버는 `DummyClient --rooms 0`에 필요한 것만 말한다: 모든 세션이 들어 있는 방 하나, 방 메시지 없음.
와이어는 `docs/protocol.ko.md`다.

| 받은 것 | 답 |
|---|---|
| HEARTBEAT NOOPREQ / PINGREQ | NOOPRES / PINGRES |
| 터널 11(LOBBY) CONNECT | sid `0.0.11.1`로 CONNECT. 세션이 방에 들어간다 |
| DATA `chat.login_req` | `chat.login_res{0, player_id}`. id는 1부터 |
| DATA `chat.chat_req` | `chat.chat_res{0}`, 그다음 보낸 쪽을 포함해 방의 모든 세션에 `chat.chat_noti` |
| 그 밖의 것 | 무시 |

- 프레임: 4바이트 big-endian 길이, 그다음 본문. 길이가 2 미만이거나 1 MiB를 넘으면 연결을 닫는다.
- protobuf: 각 언어에서 흔히 쓰는 라이브러리로 요청을 파싱하고 답을 인코딩한다. 브로드캐스트는 한 번 인코딩한다.
- 송신 큐: 세션당 최대 256 프레임. 하나 더 오면 연결을 닫는다. 비교를 잰 때의 `NetworkServer`도 같은 한도였다.
- `TCP_NODELAY`를 켠다. `NetworkServer`와 같다.
- 읽기·쓰기 버퍼는 언어의 기본 크기다(Go `bufio` 4 KiB, Rust `BufReader`/`BufWriter` 8 KiB).
- SIGINT와 SIGTERM은 프로세스를 끝낸다. `tools/bench.sh`는 SIGINT로 서버를 멈추고, 스크립트의 백그라운드 작업은 SIGINT가 무시된 채로 시작하므로 서버마다 자기 핸들러를 둔다.
- 뺀 것: 5초 타임아웃, DISCONNECT, FAILED, 설정 파일, 로그.

## 서버

| 폴더 | 언어 | 모양 | 스레드 | protobuf |
|---|---|---|---|---|
| `bench/asio` | C++20, asio | asio의 `chat_server` 예제: N개 스레드가 돌리는 `io_context` 하나, 세션마다 strand, mutex 아래의 방, 프레임마다 `async_write` 하나 | `--threads` | 이 저장소의 `chat.pb` |
| `bench/go` | Go | 연결마다 읽기·쓰기 goroutine. 쓰기 goroutine은 256칸 채널을 `bufio.Writer`로 비우고 채널이 비면 flush한다 | `GOMAXPROCS` = `--threads` | `google.golang.org/protobuf` |
| `bench/rust` | Rust, tokio | 연결마다 읽기·쓰기 task. 쓰기 task는 256칸 `mpsc`를 `BufWriter`로 비우고 비면 flush한다 | 멀티스레드 런타임, 워커 `--threads`개 | `prost` |
| `bench/node` | JavaScript, Node.js | `net` 서버, 프레임마다 `socket.write`. 보내지 못한 프레임이 256을 넘은 세션은 닫는다 | 1(이벤트 루프) | `protobufjs` |

모든 서버는 `--ip`, `--port`, `--threads`를 받는다. Node는 `--threads`를 무시한다.

## 빌드

CMake나 Visual Studio 빌드에 들어 있지 않다. Release 프리셋을 먼저 빌드한다. 스크립트는 그 `protoc`,
protobuf 라이브러리, 생성된 `chat.pb`를 쓴다.

| 서버 | 명령 | 결과 |
|---|---|---|
| asio | `bench/asio/build.sh` | `build/linux-release/bench/asio_chat` |
| Go | `bench/go/build.sh` | `build/linux-release/bench/go_chat` |
| Rust | `bench/rust/build.sh` | `build/linux-release/bench/rust_chat` |
| Node | `bench/node/build.sh` (`npm ci`를 돌린다) | `node bench/node/server.js`로 실행 |

도구: PATH에 Go, Rust(`cargo`), Node.js. Go와 Rust는 첫 빌드에서 패키지를 내려받는다.

## 측정

`tools/bench.sh --server <명령>`은 비교 서버를 띄운다:

```
tools/bench.sh --sessions 1000 --clients 8 --interval-ms 1000 --rooms 0 --server build/linux-release/bench/go_chat
tools/bench.sh --threads 1 --sessions 1000 --clients 8 --interval-ms 1000 --rooms 0 --server "node bench/node/server.js"
```

- 같은 기계, 같은 클라이언트, `NetworkServer` 표와 같은 부하.
- `NetworkServer` 쪽을 다시 재려면 태그 `v1.1.0`을 받아 그 `tools/bench.sh`를 쓴다. 모두가 든 방 하나로 같은 부하를
  준다: `--rooms 1 --chats-per-room 0 --max-members 1000`.
- 같은 스레드 수끼리 비교한다. Node는 스레드 하나로만 돈다.
