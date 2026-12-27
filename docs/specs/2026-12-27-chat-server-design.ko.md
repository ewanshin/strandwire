# wirecore 위의 채팅 서버 설계

[English](2026-12-27-chat-server-design.md) | 한국어

- 작성: 2026-12-27
- 범위: wirecore로 옮기는 일의 2단계. 2a는 여기서 다 설계한다. 2b는 개요만 정한다.

## 1. 의도

strandwire는 wirecore 코어 위의 두 프로세스가 된다: 앞에 wirecore의 `GatewayServer`, 뒤에 새 `ChatServer`,
둘 사이는 wirecore의 ZeroMQ link다. 클라이언트에게는 전과 같은 채팅 서비스가 보인다: 로그인, 채팅, 방,
방 목록. 단일 프로세스 서버(`NetworkServer`, `ServerLib`)는 새 쌍이 같게 동작한다는 것을 보이고 그것과 비교해 잴
때까지 둔다. 그다음 태그를 달고 지운다.

- strandwire는 공개 쇼케이스다. 결과는 두 프로젝트를 나란히 둔 것이 아니라 깔끔한 프로젝트 하나로 읽혀야 한다.
- 클라이언트 계약은 바뀌지 않는다. 기존 클라이언트는 고치지 않고 gateway를 상대로 동작한다.

## 2. 목표, 비목표, 반목표

목표:

- `ChatServer`는 모든 LOBBY 메시지에 `docs/protocol.ko.md` 8절대로 답하고, 순서 보장도 같다.
- 같은 연결에서 LOBBY 터널을 닫았다가 유지 시간 안에 다시 열면 로그인이 유지된다(6.1절).
- 하나의 계약 테스트 묶음이 단일 서버와 gateway + `ChatServer` 양쪽에서 통과한다.
- 측정 2단계(EchoServer 기준 대비 채팅 로직 비용)와 3단계(gateway + `ChatServer` 대 단일 서버)를
  `docs/benchmark.ko.md`에 기록한다. 통과 기준은 없다: 수치를 기록하면 2a가 끝난다.
- 2b가 끝나면 strandwire에는 `ChatLib`와 `ChatServer` 말고 자기 서버 코드가 없다.

비목표:

- `ChatServer` 여러 대, 서버 간 방 분배, 서버 발견.
- 클라이언트 와이어 변경, link 와이어 변경.
- 새 채팅 기능.

반목표:

- strandwire만 필요한 wirecore 변경. wirecore 변경은 어떤 뒷단이든 쓸 수 있을 때만 하고, wirecore에 먼저 푸시하고
  (CI 녹색), 그다음 strandwire가 서브모듈을 그 커밋으로 옮긴다. 2a에는 그런 변경이 하나 필요하다: 세션
  유지(6.1절).
- 열린 LOBBY 터널 위의 클라이언트가 볼 수 있는 곳에서 단일 서버와 다르게 동작하는 `ChatServer`.
  터널과 연결 수준의 차이는 gateway의 것이고 이미 wirecore의 `docs/protocol.ko.md` 5절에 있다(예: 닫힌 터널의 첫
  DATA는 터널을 연다).

## 3. 제약

- 클라이언트 와이어: `docs/protocol.ko.md`(wirecore도 같은 표를 자기 `docs/protocol.ko.md`에 둔다). 고정이다.
- wirecore(공개, `github.com/ewanshin/wirecore`)를 서브모듈 `third_party/wirecore`로, CI를 통과한 커밋에서 가져온다.
  지금은 `1a5850c`.
- 모든 것이 wirecore의 서드파티 라이브러리(asio, protobuf, spdlog, libzmq)를 쓴다. 단일 서버도 그렇다.
  strandwire 자신의 `third_party/asio`, `third_party/protobuf`, `third_party/spdlog` 서브모듈은 2a에서 뺀다: 같은
  커밋이고, protobuf를 두 번 `add_subdirectory`하면 충돌한다.
- 두 빌드 체계(CMake와 VS 솔루션)가 모든 것을 빌드한다. Windows, Linux(WSL2), macOS에서 확인한다.
- 저장소 규칙은 전과 같다: 주석은 영어 뒤 한국어, EN/KO 문서 쌍, clang-format, 생명주기 이름, 명령줄은
  `--ip --sid --config`이고 나머지는 설정 파일에.

## 4. 접근

| 접근 | 내용 | 절충 |
|---|---|---|
| A. 두 부분 (선택) | 2a는 단일 서버 옆에 `ChatServer`와 gateway 클라이언트를 더하고, 양쪽에서 계약을 확인하고 잰다. 2b는 단일 서버에 태그를 달아 지우고 문서를 다시 쓴다. | 비교 대상이 필요한 동안 같은 트리에 있다. 검토가 두 번이다. |
| B. 한 부분 | 단일 서버를 한 번에 지운다. 3단계는 태그에서 옛 서버를 빌드한다. | 커밋이 적다. 계약 확인과 3단계에 두 번째 트리가 필요하다. |

사용자가 A를 골랐다.

## 5. 2a: 배치

| 폴더 | 타깃 | 변경 |
|---|---|---|
| `third_party/wirecore` | wirecore의 타깃 | 새 서브모듈. CMake: `add_subdirectory`. VS: 그 프로젝트를 `strandwire.sln`에 더한다 |
| `ChatLib/` | `ChatLib`, 정적 라이브러리 | 새것. `chat_service`(wirecore `shard_service`), 방, LOBBY 핸들러 |
| `ChatServer/` | `ChatServer`, 실행 파일 | 새것. wirecore의 뒷단 생명주기 위의 `main.cpp`만 |
| `ProtoLib/` | `ProtoLib` | wirecore의 `base_config.proto`를 import하는 `chat_config.proto`가 생긴다 |
| `NetworkClient/`, `DummyClient/` | 지금과 같음 | wirecore의 라이브러리 위로 다시 만든다(7절) |
| `NetworkServer/`, `ServerLib/`, `LogLib/`, `common/` | 지금과 같음 | 2a에서는 그대로다. 계속 빌드하고 시험한다 |

- 2a 동안 두 코드가 나란히 있다. 충돌하지 않는다: include 경로(`"common/lpn/..."` 대 `"wirecore/lpn/..."`),
  namespace, 타깃 이름이 모두 다르다. 둘 다 링크하는 타깃은 없다.
- `GatewayServer`와 `EchoServer`는 서브모듈에서 빌드해 그대로 쓴다.
- `chat_config.proto`가 `base_config.proto`를 import할 수 있도록, `ProtoLib`의 protoc에 wirecore의 `wirecore/proto`를
  import 경로로 더한다. CMake와 VS 프로젝트 둘 다.

## 6. 2a: `ChatServer`

명령줄: `ChatServer --ip <ip> --sid <sid> --config <file>`. `EchoServer`와 같다.

설정 파일(`chat_config`):

| 키 | 뜻 | 기본값 |
|---|---|---|
| `log` | `base_config.proto`의 `log_config` | `EchoServer`와 같다 |
| `link` | `base_config.proto`의 `link_config` | `EchoServer`와 같다 |
| `bind_port` | link ROUTER의 포트, 필수 | - |
| `session_timeout_ms` | `EchoServer`와 같다 | `EchoServer`와 같다 |
| `threads` | 샤드 수 | `EchoServer`와 같다 |
| `room.max_members` | 방 크기 한도 | 300 |
| `linger_ms` | 터널이 닫힌 뒤 세션이 남는 시간(6.1) | 30000 |

동작:

- 세션은 LOBBY 터널 하나다: 키는 (gateway sid, tunnel, ctx). ctx는 gateway에서 클라이언트 연결을 가리키므로, 같은
  연결에서 LOBBY 터널을 다시 열면 키가 같다. 세션은 키의 해시로 샤드에 고정된다(wirecore).
- 세션은 CONNECT에서 열린다. DISCONNECT 뒤 유지 시간이 끝날 때, 세션 만료 때, 그 gateway가 죽거나 다시 시작할 때
  닫힌다.
- DATA 페이로드는 LPN 메시지 본문(msgid + protobuf) 하나다. `chat_service`는 wirecore의 `lpn::message_dispatcher`로
  디코드해 핸들러를 부른다. 파싱되지 않는 페이로드는 CLOSE 레코드로 세션을 닫는다.
- 핸들러와 그 답은 `docs/protocol.ko.md` 8절과 일대일이다: `login_req`, `chat_req`, `join_room_req`,
  `leave_room_req`, `room_list_req`, 알림 `chat_noti`와 `room_member_noti`.
- player id: 모든 샤드가 공유하는 카운터 하나, 1부터. 단일 서버와 같다(atomic, mutex 없음).
- 방:
  - 방을 맡은 샤드는 `room_id % threads`다. 멤버 목록은 그 샤드만 가지므로 입장, 퇴장, 방의 채팅 줄이 거기서
    순서가 정해진다.
  - 다른 샤드는 방마다 자기 샤드에 있는 멤버만 가진다.
  - 방의 한 줄은 맡은 샤드에서 멤버가 있는 샤드마다 post 한 번으로 간다. 그 샤드들은 멤버가 있는 gateway마다
    ctx 오름차순의 MULTICAST 레코드 하나를 보낸다. 그래서 한 줄의 비용은 멤버 수와 상관없이 최대
    (샤드 수 × gateway 수) 레코드다.
  - 방 안에서 닫히는 세션은 방에서 나가고, 다른 멤버는 `room_member_noti{joined=false}`를 받는다.
- 순서는 단일 서버와 같고 이유도 같다: **한 세션으로 가는 모든 레코드는 그 세션의 샤드가 보낸다.**
  - 보낸 쪽 자신의 `chat_noti`보다 `chat_res`가 먼저다.
  - `join_room_res` 전이나 `leave_room_res` 뒤에는 방 메시지가 없다.
  - 모든 멤버가 방의 알림을 같은 순서로 본다.
- 답(`*_res`)은 DATA 레코드다. 알림은 받는 쪽이 하나여도 MULTICAST 레코드다.
- 서비스가 다른 샤드에 닿는 방법: `ChatServer`의 `main`이 `backend_server`를 만든 뒤 모든 `chat_service`에 샤드
  목록을 준다(`backend_server::shard(i)`, `backend_shard::executor()`). 이것에는 wirecore 변경이 필요 없을 것이다.

### 6.1 세션 유지 (wirecore 변경, 먼저)

사용자 결정: 닫힌 LOBBY 터널이 세션을 바로 끝내지 않는다. 뒷단은 세션을 한동안 들고 있고, 끊긴 상태라는 것을
안다. 그 시간 안에 다시 열면 로그인이 유지된다.

- wirecore 뒷단에 서버마다 유지 시간이 생긴다(설정 키 `linger_ms`. 0이면 지금과 같으므로 `EchoServer`는 바뀌지
  않는다).
- DISCONNECT 레코드에 프레임워크는 지금처럼 DISCONNECT로 답하고, 세션을 끊긴 상태로 표시하고, 유지 타이머를
  시작한다. 서비스에 알린다(`on_detach`).
- 유지 시간 안에 끊긴 키로 CONNECT가 오면 다시 붙인다: 프레임워크가 CONNECT로 답하고 서비스에 알린다
  (`on_reattach`). `service_session`은 그대로다.
- 유지 시간이 끝나거나, 세션이 만료되거나, gateway가 죽거나 다시 시작하면 끊긴 세션을 지금처럼 닫는다
  (`on_close`).
- 끊긴 세션에는 아무것도 보내지 않는다: 그리로 가는 DATA와 MULTICAST는 프레임워크가 버린다.
- 콜백 이름은 구현하는 쪽이 정한다.

끊길 때의 `ChatServer`(사용자 결정): 세션은 바로 방에서 나가고, 다른 멤버는 `room_member_noti{joined=false}`를
받는다. 단일 서버와 같다. 로그인(player id, 이름)은 남는다. 다시 붙으면 클라이언트는 로그인된 상태이고 어느 방에도
없다. 유지 시간이 끝나면 세션이 닫히고 로그인도 사라진다.

- 단일 서버는 연결이 닫힐 때까지 로그인을 유지한다. `ChatServer`는 연결이 닫히거나, 터널이 닫힌 뒤 유지 시간이
  끝날 때까지 유지한다. 유지 시간 안에 다시 여는 클라이언트에게는 차이가 없다.
- 연결 전체가 닫히면 모든 터널이 DISCONNECT로 끝난다. 새 연결은 새 ctx를 받으므로 세션도 새것이다. 옛 세션은
  유지 시간이 끝날 때 끝난다.

### 6.2 link 과부하 (받아들인 한계)

사용자 결정: 2a에서는 받아들이고, 재고, 문서에 적는다.

- 너무 느리게 읽는 클라이언트는 단일 서버처럼 gateway의 송신 큐 한도가 끊는다.
- gateway 자체가 link의 `sndhwm` 메시지(메시지마다 최대 256 KiB)보다 더 밀리면, 뒷단의 link는 송신을 거부당하고
  gateway가 죽었다고 선언한다. 그러면 `ChatServer`는 그 gateway의 모든 세션을 버린다. 붙어 있는 것과 detach된 것
  모두다. 단일 서버에는 이런 경우가 없다.
- gateway는 `dead_after` 뒤에 조용한 뒷단이 죽었다고 선언하고 터널을 끝낸다.
- 죽은 상대에게 가라고 넘긴 묶음은 `dropped_batches`에 센다.
- 거부된 송신 자체는 `dropped_batches`에 세지 않는다. 그래서 `connected`도 세션 수와 같아야 한다.
- 모든 측정은 프로세스마다 `dropped_batches`를 기록한다. 0이어야 한다. `docs/architecture.ko.md`가 이 한계를
  적는다.

## 7. 2a: 클라이언트

- `NetworkClient`와 `DummyClient`는 wirecore의 라이브러리로 옮긴다: `wirecore::common`, `wirecore::lpn`,
  `wirecore::logging`.
- `DummyClient`에 gateway 측정에 필요한 mode가 생긴다:

| `--mode` | 동작 |
|---|---|
| `chat` (기본) | 채팅 부하, 지금과 같다 |
| `echo` | `--window` W의 창으로 closed-loop, 또는 `--window 0`으로 `--interval-ms`마다 하나씩 open-loop. 크기는 `--payload-bytes` |
| `idle` | 하트비트만 |

- `--bind-ip`는 출발 주소를 정한다(loopback 별칭으로 동시 접속).
- 2단계에서는 채팅 부하가 정확히 N명의 방을 만들어야 한다: `DummyClient --mode chat`에 방을 무작위로 고르지 않고
  차례로 채우는 옵션이 생긴다. 이름은 구현하는 쪽이 정한다.
- 두 클라이언트 모두 단일 서버를 상대로도 계속 동작한다: 클라이언트 와이어가 같다.

## 8. 2a: 테스트

| 테스트 | 확인하는 것 |
|---|---|
| `chat_test` (새것) | 프로세스 안의 `ChatLib`: 핸들러, 샤드에 걸친 방, 순서 규칙, 잘못된 페이로드에 닫기, 끊김과 다시 붙음 |
| 계약 테스트 (`smoke_test`에서) | 시나리오 목록 하나를 단일 서버와 gateway + `ChatServer`에 돌려 같은 메시지를 기대한다 |
| `dummy_client_test` (새것) | `DummyClient`의 옵션과 echo 페이로드 |
| wirecore의 `backend_test` | 유지 경우가 생긴다: 시간 안에 다시 붙음, 시간 뒤 닫힘, 끊긴 동안 gateway down, `linger_ms` 0은 지금과 같음 |
| `wire_test`, `app_test`, `smoke_test` | 2a에서는 그대로 |

- 모든 테스트의 `main()`은 대화상자 없는 초기화를 먼저 부른다(새것은 `wirecore::testing::init()`).
- 계약 테스트는 두 서버가 같게 동작한다는 증거다: 열린 LOBBY 터널에서, 그리고 유지 시간 안에 다시 열 때.
- 두 서버는 한 프로세스에 함께 있을 수 없다: 둘 다 전역 `server_log`를 정의한다. 그래서 계약 테스트는 시나리오
  소스 하나를 실행 파일 두 개로 빌드한다. 하나는 단일 서버를, 하나는 gateway + `ChatServer`를 프로세스 안에 띄운다
  (wirecore의 `gateway_test`가 방법을 보여 준다).

## 9. 2a: 측정

WSL2 `linux-release`에서 재고 `docs/benchmark.ko.md`에 기록한다:

| 단계 | 구성 | 보는 것 |
|---|---|---|
| 1 | gateway + `EchoServer` | 기준. 이 트리에서 다시 잰다 |
| 2 | gateway + `ChatServer`, N명의 방, open-loop 간격 I | `group_size` N의 `EchoServer` `multicast`와 비교한다. 간격과 세션 수가 같고 `--payload-bytes`는 채팅 페이로드와 같다: 차이가 채팅 로직이다 |
| 3 | gateway + `ChatServer` 대 단일 서버, 같은 채팅 부하 | 프로세스마다 처리량, 지연, CPU |

- gateway, 뒷단, 클라이언트의 CPU를 따로 기록한다.
- 모든 실행에서 gateway와 뒷단의 `dropped_batches`를 기록한다(6.2).
- 옛것과 새것을 번갈아 돌리고, 워밍업 한 번은 버리고, 각각 3번 돌린다.

## 10. 2a: 작업 순서

1. wirecore: 세션 유지(6.1)와 그 테스트, 문서. 승인 뒤 푸시. CI 녹색.
2. strandwire: 그 커밋의 서브모듈, 트리 전체에 wirecore의 서드파티 라이브러리, 두 빌드.
3. wirecore 위의 클라이언트와 `DummyClient`의 새 mode.
4. `ChatLib` + `ChatServer` + `chat_config.proto`와 `chat_test`.
5. 두 서버를 상대로 한 계약 테스트.
6. 측정 1-3단계와 2a의 문서.

## 11. 2b (개요)

1. 단일 서버가 있는 마지막 커밋에 `v1.1.0` 태그를 단다.
2. `NetworkServer/`, `ServerLib/`, `LogLib/`, `common/`, `ProtoLib/lobby_config.proto`, `smoke_test`, `app_test`와
   그것들만 쓰는 것을 지운다. 계약 테스트는 gateway + `ChatServer` 쪽을 남긴다.
3. `bench/`(비교 서버)는 남기고, 그 문서에 `v1.1.0`과 비교한다고 적는다.
4. `README`와 `docs/`를 두 프로세스 구조로 다시 쓴다. `docs/protocol.ko.md`는 LOBBY 메시지를 남기고 와이어는
   wirecore의 `docs/protocol.ko.md`를 링크한다. 단일 서버의 측정은 `v1.1.0`의 결과로 남는다.
5. `tools/publish_public.sh`를 지운다(더 쓰지 않는다).

2b는 2a가 끝나면 짧은 설계를 따로 쓴다.

## 12. 구현하는 쪽이 정할 것

- `ChatLib` 안의 파일과 클래스 이름(`chat_service` 말고).
- 계약 테스트가 두 서버를 띄우는 방법.
- 방을 차례로 채우는 `DummyClient` 옵션 이름.
- `chat_test`와 계약 테스트가 실행 파일 하나인지 둘인지.
