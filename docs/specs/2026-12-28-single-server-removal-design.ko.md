# 단일 서버 제거 설계

[English](2026-12-28-single-server-removal-design.md) | 한국어

- 작성: 2026-12-28
- 범위: wirecore로 옮기는 일의 2b단계. 큰 틀은 `docs/specs/2026-12-27-chat-server-design.ko.md` 11절에 있다.

## 1. 의도

strandwire는 공개 쇼케이스다. 2a 뒤에는 같은 채팅 서비스가 두 벌 있다: 단일 서버와 gateway + `ChatServer`.
2b는 단일 서버를 지워, 저장소가 wirecore 위의 채팅 서비스 하나로 읽히게 한다.

## 2. 목표, 비목표, 반목표

목표:

- strandwire의 서버 코드는 `ChatLib`와 `ChatServer`뿐이다.
- 단일 서버의 테스트만 확인하던 동작을 gateway + `ChatServer`에서도 확인한다.
- README의 성능 수치는 저장소에 있는 코드로 잰 것이다.
- 문서가 지금의 두 프로세스 구조만 설명한다. 단일 서버의 기록은 `v1.1.0`의 결과라고 밝힌다.

비목표:

- 새 채팅 기능, 여러 대의 `ChatServer`, 와이어 변경.
- wirecore 변경. 새 테스트가 gateway의 버그를 찾으면 멈추고 사용자와 정한다.

반목표:

- 테스트가 비는 커밋. 지우기 전에 먼저 옮긴다.
- 받은 코드로 재현할 수 없는 수치를 README에 두는 것.

## 3. 접근

| 접근 | 내용 | 절충 |
|---|---|---|
| A. 단계별 (선택) | 테스트를 옮기고, 태그를 달고, 지우고, 재고, 문서를 다시 쓴다. | 문제가 생긴 단계를 바로 안다. 커밋과 확인이 여러 번이다. |
| B. 한 번에 | 삭제와 문서를 커밋 하나로 한다. | 어긋나는 때가 없다. 수천 줄이라 검토하기 어렵다. |
| C. `bench/`로 옮김 | 단일 서버를 비교용으로 남긴다. | 언제든 비교한다. 중복 코드를 계속 관리하고, 의도와 맞지 않는다. |

사용자가 A를 골랐다. 삭제 뒤 문서가 어긋난 상태로 공개되지 않도록 4-7단계는 한꺼번에 푸시한다.

## 4. 작업 순서

1. 테스트를 옮긴다(5절). 세 플랫폼에서 확인한다.
2. 푸시하고 CI 녹색을 확인한다(승인 뒤).
3. 그 커밋에 `v1.1.0` 태그를 달고 태그만 푸시한다(승인 뒤). 단일 서버가 있는 마지막 버전이다.
4. 단일 서버를 지운다(6절). 두 빌드 체계와 세 플랫폼에서 확인한다.
5. 잰다(7절).
6. 문서를 다시 쓴다(8절).
7. 푸시하고 CI 녹색을 확인한다(승인 뒤).

## 5. 옮기는 테스트

새 테스트 실행 파일 `load_test`(`tests/load_test.cpp`). `tests/chat_host.h`로 gateway + `ChatServer`의 뒷단을 한
프로세스에 띄운다.

| `smoke_test`의 테스트 | gateway + `ChatServer`에서 확인하는 것 |
|---|---|
| `test_send_queue_overflow` | 읽지 않는 클라이언트는 닫힌다. 같은 방의 다른 클라이언트는 연결을 유지하고 모든 답을 받는다 |
| `test_broadcast_load` | 클라이언트 40개가 25줄씩 한꺼번에 보낸다. 모두가 1000줄을 받고, 보낸 사람마다 순서가 맞다 |
| `test_close_during_write` | 답을 보내는 중에 세션을 닫는 경쟁을 100번 일으켜도 죽지 않는다 |
| `test_fuzz_frames` | 임의 프레임을 보낸 연결은 답을 받거나 닫힌다. 그 뒤 정상 클라이언트가 채팅한다 |
| `test_max_sessions_enforced` | 한도를 넘는 연결은 바로 닫힌다. 한도 안의 연결은 남는다 |
| `test_backlog_above_os_limit` | OS 한도보다 큰 `backlog`는 포트를 잡기 전에 거부된다. gateway만 띄운다 |
| `test_max_sessions_above_file_limit` | 열린 파일 수 한도에 들어가지 않는 `max_sessions`는 포트를 잡기 전에 거부된다. gateway만 띄운다 |

- `chat_host`에 gateway의 `max_sessions`를 정하는 옵션이 생긴다.
- 나머지 `smoke_test`와 `app_test`는 지워도 된다. 방과 LOBBY 메시지는 `contract_gateway_test`와 `chat_test`가,
  설정과 시작 단계는 wirecore의 테스트가 확인한다. 지우기 전에 테스트마다 대응하는 것을 표로 적어 확인한다.
- 빠른 간헐 실패를 찾기 위해 `load_test`를 Windows와 Linux에서 50번 돌린다.

## 6. 지우는 것과 남기는 것

| 대상 | 처리 |
|---|---|
| `NetworkServer/`, `ServerLib/`, `LogLib/`, `common/` | 지운다 |
| `ProtoLib/lobby_config.proto` | 지운다 |
| `smoke_test`, `app_test`, `contract_single_test`, `tests/test_support.h` | 지운다 |
| `wire_test` | `wirecore::lpn` 위로 옮기고 줄인다. `docs/protocol.ko.md`에 남는 `chat` 메시지의 바이트 예시와 msgid 값만 확인한다. 와이어 자체는 wirecore의 `wire_test`가 확인한다 |
| `contract_gateway_test`, `chat_test`, `dummy_client_test` | 남긴다 |
| `bench/` | 남긴다. `v1.1.0`과 비교한 기록이다 |
| `tools/bench.sh` | 남긴다. `bench/`의 서버를 돌린다. `--server`가 필수가 되고 `--max-members`는 없어진다 |
| `tools/publish_public.sh` | 지운다. 더 쓰지 않는다 |

- VS 솔루션에서 프로젝트 6개가 빠지고 `load_test`가 들어온다: strandwire 10개, wirecore 9개.
- CTest 테스트는 6개다: `wire_test`, `dummy_client_test`, `chat_test`, `load_test`, `contract_gateway_test`,
  `check_vs_sync`.

## 7. 측정

README의 새 표를 위해 WSL2 `linux-release`에서 잰다.

- 부하: 세션 1000개가 모두 한 방에 있다. 요청 500k, 1M, 2M, 4M, 6M, 8M msg/s.
- 새 구조: gateway 스레드 4개, `ChatServer` 스레드 1개. 서버 스레드가 모두 5개라고 표에 적는다.
- 단일 서버: `v1.1.0`의 빌드, 스레드 4개. 같은 날 같은 기계에서 번갈아 돌린다.
- 클라이언트 프로세스: 4M까지 8개, 그 위는 20개. 두 서버가 같다. `bench_gateway.sh`는 방 인원이 클라이언트 수의
  배수여야 하므로 16개를 쓸 수 없다.
- 각각 워밍업 한 번은 버리고 3번의 중앙값과 범위를 적는다.
- 모든 실행에서 `connected`와 `dropped_batches`를 기록한다.
- 결과가 단일 서버보다 낮아도 그대로 싣는다.

## 8. 문서

| 문서 | 처리 |
|---|---|
| `README` | 두 프로세스 구조로 다시 쓴다: 구조 그림, 설계 하이라이트, 새 성능 표와 차트, 구성, 실행. wirecore가 무엇이고 어디 있는지 적는다 |
| `docs/architecture` | 단일 서버 절을 지우고 `ChatLib`, `ChatServer`, 클라이언트, 테스트를 설명한다. gateway와 뒷단의 틀은 wirecore의 문서를 링크한다 |
| `docs/protocol` | LOBBY 메시지, 오류 코드, 흐름, `chat` 바이트 예시를 남긴다. 와이어는 wirecore의 `docs/protocol.ko.md`를 링크한다 |
| `docs/startup` | 두 프로세스의 시작, 실패, 정지로 다시 쓴다. 실제 로그를 싣는다 |
| `docs/build` | 지운 타깃과 명령을 뺀다. Linux Release의 경고도 적는다 |
| `docs/benchmark` | 7절의 결과를 앞에 둔다. 단일 서버의 결과는 `v1.1.0`의 기록으로 묶는다 |
| `docs/specs/` | `bench-servers`는 `NetworkServer`가 `v1.1.0`의 서버라고 밝힌다. 나머지 스펙은 기록이라 그대로 둔다 |
| `docs/send-path` | 사용자가 다듬는 중이다. 2b는 고치지 않는다 |

## 9. 구현하는 쪽이 정한 것

- 새 테스트를 `chat_test`에 넣지 않고 `load_test`로 나눈다. 오래 걸리는 것과 기능 확인을 따로 돌릴 수 있다.
- CMake 타깃 `netsys_options`를 `strandwire_options`로 바꾼다. 옛 이름이 남는 유일한 곳이다.
- 2b가 끝나면 `v2.0.0` 태그를 제안한다. 서버 실행 파일과 설정 파일이 바뀌기 때문이다.
