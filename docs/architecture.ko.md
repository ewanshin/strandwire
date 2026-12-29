# 아키텍처

[English](architecture.md) | 한국어

코드가 무엇이고 어떻게 도는지: 두 서버 프로세스, 프로젝트, `ChatServer`가 세션과 방을 다루는 방법, 클라이언트, 테스트가
확인하는 것. 메시지는 `docs/protocol.ko.md`에, 빌드와 실행은 `docs/build.ko.md`에 있다.

gateway, 뒷단의 틀, 둘 사이의 link는 wirecore의 것이다. 그 설계는
[wirecore의 `docs/architecture.ko.md`](https://github.com/ewanshin/wirecore/blob/master/docs/architecture.ko.md)에 있다.
이 문서는 이 저장소에 있는 것을 적는다.

## 개요

standalone asio 1.38.2 + C++20 코루틴 위의 TCP 채팅 서비스와 클라이언트 둘. 서버 쪽은 프로세스 둘이다:

```
client -- TCP, LPN --> GatewayServer -- ZeroMQ link --> ChatServer
```

| 프로세스 | 출처 | 하는 일 |
|---|---|---|
| `GatewayServer` | wirecore | 클라이언트 연결, 프레이밍, 하트비트, 타임아웃, 송신 큐 한도. 터널 DATA를 link로 넘긴다 |
| `ChatServer` | `ChatServer/`, `ChatLib/` | 로그인, 채팅, 방, 방 목록(`docs/protocol.ko.md` 8절). `bind_port`에서 gateway를 받는다 |

- wirecore는 별도의 공개 저장소(<https://github.com/ewanshin/wirecore>)이고, 여기의 하나뿐인 git 서브모듈
  (`third_party/wirecore`)이다. 애플리케이션과 무관한 서버 코드를 담는다.
- wirecore 자신의 서브모듈이 third-party 라이브러리다: asio, protobuf(`v3.21.12`), spdlog(`v1.17.0`, header-only),
  libzmq(`v4.3.5`).
- 모든 문자열은 UTF-8이고 로그 문자열은 영어다.

### 버전

| 태그 | 날짜 | 내용 |
|---|---|---|
| `v0.2.0` | 2026-09-19 | asio + CMake, LPN 프레이밍 + protobuf |
| `v0.3.0` | 2026-09-22 | 중복 길이 필드 제거, `type_`를 값 하나당 연산 하나로 평탄화(와이어 변경) |
| `v1.0.0` | 2026-12-22 | 서버 프로세스 하나(`NetworkServer`). 단계로 나눈 시작과 환경 파일 |
| `v1.1.0` | 2026-12-28 | 채팅방. `NetworkServer` 옆에 `GatewayServer` 뒤의 `ChatServer`. `NetworkServer`가 있는 마지막 버전 |
| `v2.0.0` | 2026-12-28 | `GatewayServer` + `ChatServer`만 남고 `NetworkServer` 삭제(서버 실행 파일과 설정 파일이 바뀐다) |

`NetworkServer`를 지울 때 클라이언트 와이어는 바뀌지 않았다. 그 서버의 설계는 태그 `v1.1.0`의
`docs/architecture.ko.md`에 있다.

## 프로젝트

폴더 하나 = CMake 타깃 하나 = vcxproj 하나이고 이름이 같다. 예외는 `tests/`(실행 파일 다섯)다.

| 프로젝트 | 종류 | 폴더 | 의존 | 요약 |
|---|---|---|---|---|
| `ProtoLib` | 정적 lib | `ProtoLib/` | protobuf, wirecore (proto) | `.proto` 파일과 생성 코드 |
| `ChatLib` | 정적 lib | `ChatLib/` | ProtoLib, wirecore (backend) | LOBBY 서비스: 로그인, 채팅, 방 |
| `ChatServer` | 실행 파일 | `ChatServer/` | ChatLib, wirecore (common) | `ChatLib`과 wirecore의 `backend_app`을 잇는 `main()` |
| `NetworkClient` | 실행 파일 | `NetworkClient/` | ProtoLib, wirecore (common, lpn, logging) | 대화형 콘솔 채팅 클라이언트 |
| `DummyClient` | 실행 파일 | `DummyClient/` | ProtoLib, wirecore (common, lpn, logging) | 부하 테스트 클라이언트 |
| `wire_test` | 테스트 | `tests/` | ProtoLib, wirecore (lpn, testing) | `docs/protocol.md`의 바이트 예제와 msgid |
| `dummy_client_test` | 테스트 | `tests/` | wirecore (common, lpn, testing) | DummyClient 옵션, echo 페이로드, 방, 진행 줄 |
| `chat_test` | 테스트 | `tests/` | ChatLib, wirecore (gateway, testing) | gateway 뒤의 `ChatLib`, 한 프로세스 |
| `load_test` | 테스트 | `tests/` | ChatLib, wirecore (gateway, testing) | 같은 쌍에 부하와 잘못된 사용, 그리고 시작할 때 |
| `contract_gateway_test` | 테스트 | `tests/` | ChatLib, wirecore (gateway, testing) | `docs/protocol.md` 8절의 LOBBY 계약 |

빌드는 wirecore의 `GatewayServer`와 `EchoServer`도 만든다. `EchoServer`는 gateway만 따로 잴 때 쓰는 뒷단이다.

그 밖의 폴더와 파일:

- `strandwire.sln`, `strandwire.props`, `strandwire.config.props` - 손으로 관리하는 VS 솔루션과 공유 속성 시트.
- `tools/bench_gateway.sh` - `GatewayServer`와 그 뒷단(`ChatServer` 또는 `EchoServer`)에 부하를 준다
  (`docs/benchmark.ko.md`).
- `tools/bench.sh` - `bench/`의 비교 서버에 같은 일을 한다(`docs/specs/bench-servers.ko.md`).
- `.github/workflows/ci.yml` - 세 OS에서 GitHub Actions 빌드와 테스트(`docs/build.ko.md`, "GitHub Actions").
- `docs/specs/` - 설계 문서. 쓴 때의 내용 그대로 둔다.

### ProtoLib

`.proto` 파일(`chat.proto`, `error_code.proto`, `chat_config.proto`)과 protoc 생성 코드의 정적 라이브러리.

- 생성 코드는 커밋하지 않는다. CMake는 `<build>/ProtoLib/gen`, VS는 `build\vs\gen`에 둔다.
- 사용하는 쪽은 `#include "chat.pb.h"`라고 쓴다.
- 패키지와 메시지 이름이 msgid를 결정한다. **이름을 바꾸면 와이어 계약이 바뀐다.**
- 규약: `docs/protocol.ko.md` 8절. 오류 코드는 도메인별로 100 단위 범위다(9절).

## ChatServer

`main.cpp`는 wirecore의 `backend_app`에 함수 둘을 준다: 환경 파일을 읽는 `load_chat_file`, 샤드마다 `chat_service`를
만드는 함수. 나머지는 `backend_app`이 한다: 명령줄, 로거, link, 스레드, 정지. 시작, 실패, 정지는
`docs/startup.ko.md`에 있다.

```
ChatServer    --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer/chat_config.example.json
GatewayServer --ip 127.0.0.1 --sid 0.0.2.1  --config ChatServer/gateway_config.example.json
```

- 명령줄은 인스턴스가 누구인지(`--ip`, `--sid`)와 환경 파일이 어디 있는지(`--config`)를 말한다. 나머지는 모두 파일에
  있다. 그래서 둘 사이에 우선순위가 없다.
- gateway의 파일이 뒷단을 적는다: `"backends":[{"sid":"0.0.11.1","endpoint":"tcp://127.0.0.1:19200"}]`. 그 키는
  wirecore의 `docs/architecture.ko.md`, "GatewayServer"에 있다.
- Ctrl+C, SIGINT, SIGTERM이 어느 서버든 종료 코드 0으로 멈춘다.

환경 파일(스키마 `ProtoLib/chat_config.proto`). 모르는 키는 먼저, 따로 거부한다. 그다음 범위를 벗어난
값을 모두 한꺼번에 알린다. `threads`와 `session_timeout_ms`의 0은 기본값을 뜻한다.

| 키 | 뜻 | 기본값 |
|---|---|---|
| `log.level`, `log.dir`, `log.console` | trace..fatal 또는 off, 날짜별 로그 파일의 폴더, 콘솔 출력 | `info`, 없음(파일 없음), `true` |
| `link.*` | PING 주기, 죽음 판정 시간, 큐 길이, ZeroMQ 스레드 | wirecore의 값 |
| `bind_port` | link 포트, 1..65535 | 필수 |
| `session_timeout_ms` | 레코드가 이만큼 없는 세션을 닫는다 | 15000 |
| `threads` | 샤드 수, 샤드마다 스레드 하나, 1..256 | 1 |
| `room.max_members` | 방 인원 한도, 1..65535 | 300 |
| `linger_ms` | 터널이 닫힌 뒤 세션이 남는 시간. 0은 끔 | 30000 |

### ChatLib

| 파일 | 내용 |
|---|---|
| `chat_service.h` | `chat_service`. 메시지 핸들러와 샤드 사이의 post. 샤드마다 하나 |
| `chat_rooms.h` | `chat_rooms`. 샤드 하나가 보는 방. 스레드도 소켓도 없다 |
| `chat_shared.h` | `chat_shared`. 샤드들이 함께 쓰는 것: 옵션, 플레이어 id 카운터, 다른 샤드로 가는 길 |
| `chat_options.h` | `chat_options`와 `load_chat_file` |

### 세션과 스레드

- 세션은 LOBBY 터널 하나다: (gateway sid, tunnel, ctx). ctx는 gateway에서 클라이언트 연결을 가리킨다.
- 세션은 `ChatServer`의 샤드 하나에 산다. 그 키의 해시로 고른다. 샤드는 `io_context` 하나를 가진 스레드 하나다.
- 세션과 방의 상태는 그 샤드의 스레드에서만 만진다. 그래서 mutex가 필요 없다. 바뀌는 값 중 함께 쓰는 것은 플레이어 id
  카운터 하나이고 atomic이다.
- 다른 샤드의 일은 `asio::post`로 그 샤드에 넘긴다.
- post와 그 답 사이에 상태가 바뀔 수 있다. 그동안 세션이 닫히거나 나갈 수 있다. 답은 세션의 키와 ticket을 싣고, 더는
  맞지 않는 답은 버린다.

### 방

- 방은 샤드 `room_id % threads`가 맡는다. 맡은 샤드만 멤버 목록을 가지므로 정원 확인, 입장, 퇴장, 줄의 순서가 거기서
  정해진다. 다른 샤드는 자기 멤버만 가진다.
- 입장: 세션의 샤드가 입장 중으로 표시하고 맡은 샤드에 post한다. 맡은 샤드가 한도를 확인하고, 멤버를 더하고, 다른
  멤버에게 알린다. 그리고 되돌려 post하면 세션의 샤드가 `join_room_res`를 보낸다.
- 채팅: 세션의 샤드가 인코딩한 줄을 맡은 샤드에 post한다. 맡은 샤드는 멤버가 있는 샤드마다 한 번 post한다. 그 샤드들은
  멤버가 있는 gateway마다 MULTICAST 레코드 하나를 ctx 오름차순으로 보낸다.
- 그래서 줄 하나의 비용은 인원과 관계없이 많아야 샤드 수 × gateway 수 레코드다. gateway는 레코드 하나로 LPN 프레임
  하나를 만들어 받는 이들이 함께 쓴다.
- 퇴장: 세션의 샤드가 먼저 자기 목록에서 빼므로 그 뒤 방의 메시지가 닿지 않는다. 그다음 맡은 샤드에 post한다.
- 방 목록: 세션의 샤드가 모든 샤드에 맡은 방을 묻는다. 마지막 답이 목록을 정렬해 보낸다.
- 스레드가 하나면 모든 post가 그 스레드에 머문다. `docs/benchmark.ko.md`의 부하에는 스레드 하나로 충분했다.

순서: **한 세션으로 가는 모든 레코드는 그 세션의 샤드가 보낸다.** 그래서:

- `chat_res`가 보낸 쪽 자신의 `chat_noti`보다 먼저 온다.
- 방의 메시지는 `join_room_res` 전에도, `leave_room_res` 뒤에도 오지 않는다.
- 모든 멤버가 방의 메시지를 같은 순서로 본다.

### linger

- LOBBY 터널의 DISCONNECT는 세션을 detach한다. 방에서는 바로 나가고, 다른 멤버는
  `room_member_noti{joined=false}`를 받는다.
- `linger_ms` 안에 같은 연결에서 CONNECT하면 다시 붙는다. 로그인은 남고 방에는 없다.
- 시간이 끝나면 세션이 닫히고 로그인이 사라진다.
- `ChatServer`는 터널이 닫히면 `disconnected`를, 로그인이 사라지면 이유와 함께 `logged out`을 로그한다.
  둘 다 `login ok`처럼 info 레벨이고 로그인한 세션만 찍는다. `linger_ms`가 0이면 `logged out`만 나온다.
- 새 연결은 새 ctx이므로 새 세션이다.

### 과부하

- 너무 느리게 읽는 클라이언트는 송신 큐가 1 MiB나 4096프레임을 넘게 될 때 gateway가 닫는다. 다른 클라이언트에는
  영향이 없다.
- link에서 양쪽은 상대에게 갈 메시지를 많아야 `link.sndhwm`개(기본 10000) 쌓는다. 메시지 하나는 묶음 하나이고
  보통 256 KiB까지다. 합해서 약 2.5 GiB다. 그보다 큰 레코드는 혼자 간다.
- 그것을 넘는 송신은 거부되고, 보낸 쪽은 상대가 죽었다고 선언한다. `send refused`를 로그에 남긴다.
- gateway가 그만큼 밀리면 `ChatServer`는 그 gateway의 모든 세션을 버린다. 그러면 gateway는 침묵을 보고 그 세션들의
  LOBBY 터널을 닫는다.
- 죽은 상대에게 가라고 샤드가 넘긴 묶음은 link stats 줄의 `dropped_batches`에 센다.

## 클라이언트

- 둘 다 단일 스레드 `io_context`에서 코루틴 셋을 돌린다: 수신 루프, 하트비트, (DummyClient는) 채팅 타이머.
- 송신은 동기 `write_frame`이다.
- 받은 DATA는 클라이언트 자신의 `message_dispatcher`를 거쳐 멤버 함수 핸들러로 간다.

### NetworkClient

사람이 쓰는 콘솔 채팅 클라이언트. 서버 기능을 손으로 확인할 때 쓴다.
사용법: `NetworkClient <host> <port> <name>`.

- 접속하면 anycast로 LOBBY 터널을 열고, 서버의 sid를 받고, 자동으로 로그인한다.
- 입력 한 줄 = 지금 방으로 가는 채팅 메시지 하나. `/join <방>`으로 방에 들어가고 `/leave`로 나간다.
- `/rooms`는 방 목록을 한 줄로 보인다: `ROOMS [7: 2/300] [8: 1/300]`, 또는 `ROOMS none`.
  `quit`으로 끝낸다.
- 입장과 퇴장 결과, 방의 멤버 알림은 로그 줄이다. 방 밖에서 채팅하면 `CHAT FAILED [NOT_IN_ROOM]`을 로그에 남긴다.
- 3초마다 NOOP 하트비트를 보낸다.
- `io_context`는 백그라운드 스레드에서 돈다. 메인 스레드는 stdin만 읽는다. 입력은 `asio::post`로 io 스레드에 넘겨
  소켓 접근을 단일 스레드로 유지한다.
- 로그인 응답 전의 입력은 "not logged in yet"을 출력하고 버린다.

### DummyClient

부하 테스트 클라이언트. 자동 테스트는 지속되는 부하를 덮지 않는다. 서버의 스레딩이나 송신 경로를
바꾼 뒤에는 이것으로 확인한다.

- 단일 스레드 `io_context` 위의 세션 N개.
- 읽기 한 번이 도착한 프레임들을 1 KB까지 가져온다. 서버보다 클라이언트가 먼저 한계에 닿지 않게 하기 위해서다.
- 세션마다: 터널 열기 → `UserName<n>`으로 로그인 → 0..interval-1 ms 임의 지연 → 반복:
  1. 1..`--rooms` 중 직전 방이 아닌 임의의 방에 들어간다. `ROOM_FULL`이면 한 주기 기다리고 다른 방을 고른다.
  2. 주기마다 한 줄씩 `--chats-per-room`줄을 채팅한다.
  3. 마지막 줄의 되돌림이 오도록 한 주기 기다린 뒤 나간다.
- 하트비트도 보낸다.
- 채팅 줄은 `#<seq>`로 끝난다. 세션이 자기 줄을 되돌려 받으면(자기 이름과 대기 중인 `<seq>`를 담은 `chat_noti`)
  그 왕복 시간이 지연 표본 하나다. 와이어는 바뀌지 않는다.
- 옵션: `--ip --port --session --duration --interval-ms`(기본 1000) `--first-index`(기본 1001)
  `--rooms`(기본 10) `--chats-per-room`(기본 10) `--room-size`(기본 0) `--mode chat|echo|idle`(기본 chat)
  `--window`(기본 1) `--payload-bytes`(기본 32) `--bind-ip` `--report-sec`(기본 5)
  `--log-level` `--log-dir`.
- N > 0인 `--room-size N`: 세션마다 `(<n> - first-index) / N + 1` 방에 한 번 들어가 거기서 계속 채팅한다.
  `--rooms`와 `--chats-per-room`은 무시한다.
- `--mode echo`는 채팅 대신 시각을 담은 DATA를 보내고, `--mode idle`은 하트비트만 보낸다. DATA를 되돌려 주는 서버,
  예를 들어 `GatewayServer` 뒤의 wirecore `EchoServer`가 필요하다(`tools/bench_gateway.sh`).
- `--rooms 0`은 입장 없이 채팅한다. 방이 없는 `bench/`의 서버들을 위한 것이다. `ChatServer`는
  `NOT_IN_ROOM`으로 답한다. `--chats-per-room 0`은 첫 방에서 나가지 않는다.
- `--first-index`는 `UserName<n>`의 첫 `<n>`이다. 한 서버에 프로세스 여러 개를 붙이면 범위가 겹치지 않아야 한다.
- 도는 동안 `--report-sec`초마다 진행 줄 하나를 로그한다. 세션 수와 상관없다. 0이면 끈다.

  ```
  start: 100 sessions -> 127.0.0.1:10000, 10 rooms, 10 lines per room, a line every 1000 ms, until Ctrl+C
  all 100 sessions logged in after 0.2 s
  [   5s] connected 100/100 | in rooms 100 | joins 100 | sent 91/s | received 985/s | p50 1.2 ms p99 4.0 ms
  [  10s] connected 63/100 (37 lost) | in rooms 63 | joins 28 | sent 70/s | received 520/s | p50 1.1 ms p99 3.8 ms
  ```

  - `connected`: 로그인했고 아직 열린 세션 수와 전체 수. `lost`: 서버나 오류가 닫은 세션 수.
  - `in rooms`: 지금 방에 있는 세션 수. `joins`, `p50`, `p99`: 앞 줄 이후의 값.
  - `sent`, `received`: 앞 줄 이후의 초당 수.
  - `echo`의 줄에는 방이 없다. `idle`의 줄에는 `connected`만 있다.
  - 이 줄들은 info 레벨이다. `--log-level warn`이면 숨겨진다. 입장, 퇴장, 채팅마다 찍는 줄은 없다.
- 세션 실패는 처음 5개만 error로 로그한다. 나머지는 debug 레벨이고 `lost`에 센다.
- `--duration`(초) 0이면 Ctrl+C까지, 또는 모든 세션이 닫힐 때까지 돈다. 아니면 그 시간 뒤에 끝난다.
- 끝날 때 통계 한 줄을 stdout의 마지막 줄로 출력한다. Ctrl+C로 끝내도 같다:
  `sessions logged_in connected chats_received throughput_msg_per_s latency_p50_ms latency_p99_ms latency_samples
  rooms_joined room_full member_notis` (`key=value`, 측정 스크립트가 파싱한다).
  - `room_full`은 `ROOM_FULL`을 받은 입장 수, `member_notis`는 받은 `room_member_noti` 수다.
  - `connected`는 끝날 때 아직 열린 세션 수다. `logged_in`보다 작으면 서버가 일부를 닫았다는 뜻이다.
  - `throughput_msg_per_s`는 연결과 로그인 구간을 포함한 전체 실행 시간 동안의 `chats_received`이다.
  - 지연 백분위수는 모든 표본에 대한 nearest-rank이며, 표본이 없으면 0이다.
- 모든 세션이 로그인했으면 종료 코드 0. 스크립트의 합격/불합격 판정에 쓸 수 있다.
- 프로세스 하나는 스레드 하나에 동기 쓰기다. 초당 약 10만 건 넘게 받으면 서버보다 먼저 병목이 될 수 있다.
  측정 스크립트의 `--clients`로 부하를 나눈다(`docs/benchmark.ko.md`).

## 문자열과 콘솔

- proto2에서 protobuf는 UTF-8이 아닌 문자열을 오류 로그만 남기고 통과시킨다. 그래서 `ChatServer`가 이름과 채팅 텍스트를
  `utf8::is_valid`로 확인해 거부한다.
- Windows 콘솔은 입력을 현재 코드 페이지(한국어 시스템은 CP949)로 전달한다. `NetworkClient`는 wirecore의
  `common/console.h` 헬퍼로 변환한다:
  - `console::read_line` - 콘솔이면 `ReadConsoleW` → UTF-8, 파이프면 그대로 통과.
  - `console::arg_to_utf8` - 명령줄 인자. 서버는 인자 전체를 `console::utf8_args`로 바꾼다.
  - `console::init_utf8_output` - 콘솔 출력 코드 페이지를 UTF-8로 바꾸고 종료 시 되돌린다.
- 콘솔 **입력** 코드 페이지를 UTF-8로 바꾸는 방법은 쓰지 않는다. 오래된 conhost가 한국어를 NUL로 전달한다.
- 로그는 모듈마다 매크로 하나를 거친다: `ChatLib`은 `server_log`(wirecore), 클라이언트는 각 폴더 `client_log.h`의
  `client_log`. `start()` 전이나 `stop()` 뒤의 로그는 조용히 버려진다.

## 생명주기 메서드 이름

생명주기를 가진 모든 객체는 이 이름을 항상 짝으로 쓴다:

| 메서드 | 뜻 | 되돌리는 것 |
|---|---|---|
| `pre_init_instance` | 다른 모든 것보다 먼저 필요한 것: 설정을 받아 검증, 로거 시작, 의존성 확인 | `exit_instance` |
| `init_instance` | 자원 확보: DB 연결, 에셋, 핸들러 등록, 소켓 bind/listen(아직 accept는 안 함) | `exit_instance` |
| `start` | 동작 시작: 스레드, accept, 타이머, 다른 서버로의 연결 | `stop` |

- `exit_instance`는 `init_instance`와 `pre_init_instance`가 확보한 것을 역순으로 해제한다. `stop`은 `start`가
  시작한 것을 끝낸다(join 포함). 해체는 구성의 역순이다.
- 연결 객체(클라이언트 세션)는 `start`/`close`를 쓴다. 소켓을 닫는 것이 이 영역의 용어이고, 세션이 시작한 모든 것을
  끝낸다.
- 종료 코드는 작은 양수이며 실패할 수 있는 생명주기 메서드마다 하나다(1 config/logger, 2 init, 3 start).
  종료 상태는 POSIX에서 8비트, Windows에서 부호 없는 32비트라서 음수 코드는 255나 4294967295로 보인다.

## 테스트

CTest에 여섯이 등록되어 있다: "프로젝트"의 실행 파일 다섯과, vcxproj와 CMake의 소스 목록이 같은지 확인하는 CMake
스크립트 `check_vs_sync`(`tests/check_vs_sync.cmake`).

```
ctest --preset windows-msvc                                   # all
ctest --preset windows-msvc -R chat_test --output-on-failure  # one
.\build\vs\Debug\bin\chat_test.exe                            # run the VS build directly
```

- `chat_test`, `load_test`, `contract_gateway_test`는 wirecore의 gateway와 `ChatLib`의 뒷단을 한 프로세스에서 띄우고
  (`tests/chat_host.h`) 임시 포트의 실제 TCP 소켓으로 접속한다. 서버 코드를 디버그하려면 VS에서 하나를 시작 프로젝트로
  둔다.
- 모든 테스트는 `main()` 첫 줄에서 `wirecore::testing::init()`을 부른다. 새 테스트 실행 파일도 같이 해야 한다.
  - 출력 버퍼링을 끈다.
  - Windows에서 CRT 단언, `abort`, 접근 위반이 **대화상자 없이** stderr로 간다.
- 프레임워크 없이 `CHECK` 매크로만 쓴다(실패하면 위치를 출력하고 코드 1로 끝난다).
- 간헐적 실패는 실행 파일을 수십 번 돌리며 실패 횟수를 세어 조사한다
  (`$LASTEXITCODE`를 모으는 PowerShell `for` 루프).
- 와이어, link, gateway, 뒷단의 틀은 wirecore 저장소에서 테스트한다.

### wire_test

**기대 바이트 문자열이 모든 클라이언트와의 계약이다.** 메시지를 의도적으로 바꿀 때만 고친다. `ProtoLib/chat.proto`의
메시지를 인코딩해 `docs/protocol.md` 11절의 예제, 8절의 msgid 값 12개와 비교한다(`test_documented_examples`).

### contract_gateway_test

`docs/protocol.md` 8절 답 표의 행을 클라이언트에서만 보고 확인한다(`tests/contract/lobby_scenarios.cpp`).
시나리오는 서버 헤더를 include하지 않으므로 구현이 아니라 와이어를 확인한다.

### chat_test

| 테스트 | 확인하는 것 |
|---|---|
| `test_load_chat_file` | 환경 파일의 키, 기본값, 거부하는 값 |
| `test_login_chat_one_room`, `test_replies` | 로그인, 채팅, UTF-8 한국어, CP949 바이트 거부, 나머지 모든 답 |
| `test_rooms_across_shards`, `test_ordering_join_leave` | 여러 샤드의 멤버, 순서 규칙 |
| `test_room_full`, `test_room_list`, `test_room_id_edges` | 정원, 목록, 가장 크고 작은 id |
| `test_bad_payload_closes` | 파싱되지 않는 메시지는 연결을 닫는다 |
| `test_reopen_keeps_login`, `test_reopen_after_linger_is_logged_out` | linger |
| `test_close_during_cross_shard_join`, `test_linger_end_after_abandoned_join` | 입장이 다른 샤드에 가 있는 동안 사라지는 세션 |

### load_test

| 테스트 | 확인하는 것 |
|---|---|
| `test_send_queue_overflow` | 읽기를 멈춘 클라이언트는 OS의 소켓 버퍼에 따라 32 KiB 줄 40-90개 뒤에 닫힌다. 같은 방의 보내는 쪽은 남아서 모든 `chat_res`를 받는다 |
| `test_broadcast_load` | 한 방의 클라이언트 40개가 한꺼번에 25줄씩 보낸다. 모두가 1000줄 전부를, 보낸 사람마다 순서대로 받는다 |
| `test_close_during_write` | gateway가 답을 보내는 중인 세션을 닫는다. 100번 |
| `test_fuzz_frames` | 연결 150개가 임의 프레임을 1-12개씩 보낸다(고정 시드). 무엇이 따라와야 하는지는 보낸 바이트가 정한다: 잘못된 프레임은 연결을 닫고, 맞는 프레임들은 `ChatServer`가 페이로드를 거부하지 않는 한 모든 하트비트에 답을 받고, 덜 온 프레임은 기다린다. 먼저 방에 있던 클라이언트는 라운드마다 채팅하고, 그 뒤에도 남아 있다 |
| `test_max_sessions_enforced` | 한도를 넘는 연결은 닫힌다. 한도 안의 연결은 남는다 |
| `test_backlog_above_os_limit`, `test_max_sessions_above_file_limit` | OS가 감당하지 못하는 한도는 포트를 잡기 전에 거부한다. 그런 한도가 없는 Windows에서는 건너뛴다 |
| `test_connect_before_start` | `init_instance()`와 `start()` 사이에 연결한 클라이언트를 `start()` 뒤에 처리한다 |
| `test_unknown_type_and_ping` | 모르는 패킷 타입은 무시한다. PINGREQ에는 PINGRES로 답한다 |
| `test_log_folder_that_cannot_be_made` | `ChatServer`는 요청받은 로그 파일 없이 시작하지 않는다 |

지속되는 부하는 테스트가 덮지 않는다. 스레드나 송신 경로를 바꾼 뒤에는 `DummyClient`로 확인한다.

### 손으로 확인한 것

테스트의 stdin은 콘솔이 아니라서 덮지 않는다: Windows 콘솔에 한국어 입력(`console::read_line`), 사용자가 확인
(2026-09-19).

## 변경 절차

**메시지 추가.** msgid는 자동이다.

1. `ProtoLib/chat.proto`에 정의한다.
2. `ChatLib/chat_service.cpp`의 `chat_service::call`에 `on_xxx(const chat::xxx&)`를 쓰고, 생성자에 `lobby_.regist` 한
   줄을 더한다.
3. 클라이언트에서는 생성자에 `lobby_.regist(&client_session::on_xxx)`.
4. `docs/protocol.ko.md`("메시지 추가"), `wire_test`, 계약 시나리오를 갱신한다.

**와이어 변경.** 와이어는 wirecore의 것이다. 그 `docs/protocol.ko.md` 15.3절을 따르고, 여기의 서브모듈을 옮긴다. 모든
클라이언트가 함께 바뀌어야 한다.

**설정 키 추가.** `ProtoLib/chat_config.proto`에 더하고 `load_chat_file`에서 읽고 확인한다.
`ChatServer/chat_config.example.json`, `ChatServer/main.cpp`의 usage 텍스트, `test_load_chat_file`, 이 문서의 표에도
더한다.

소스 파일 추가, `.proto` 추가, 변경 검증: `docs/build.ko.md`의 "변경 절차".

## 기원

- zeliard/EasyGameServer(MIT, 2013)를 줄여 다시 쓴 것. 고지는 `NOTICE`에 있다.
- 2020, 첫 버전: WinSock2 overlapped I/O + APC 서버.
- 2026-09-17: asio + CMake로 완전히 다시 씀.
- 2026-12-27: 공용 서버 코드를 wirecore로 옮기고, 채팅 서비스를 gateway 뒤로 옮김.
- DummyClient의 동작(로그인 뒤 매초 채팅, `UserName<n>` 이름)은 EasyGameServer에서 왔다.
