# 아키텍처

[English](architecture.md) | 한국어

코드가 무엇이고 어떻게 도는지: 폴더와 빌드 타깃, 각 프로젝트, 와이어 프로토콜 요약, 스레드 모델, 세션과 서버의
생명주기, 테스트가 확인하는 것. 프로토콜 자체는 `docs/protocol.ko.md`에 정의되어 있다. 빌드와 실행은
`docs/build.ko.md`에 있다.

## 현재 상태

최신 태그 `v1.0.0`(2026-12-22).

- `v0.2.0`(2026-09-19): asio + CMake 이식, LPN 프레이밍 + protobuf 프로토콜.
- `v0.3.0`(2026-09-22): 중복 길이 필드 제거, `type_`를 값 하나당 연산 하나로 평탄화(와이어 변경).
- `v1.0.0`(2026-12-22, 와이어 변경 없음):
  - 시작을 `pre_init_instance`/`init_instance`/`start`로 나누고 종료 코드 1/2/3을 둔다.
  - 서버 명령줄에는 `--ip`, `--sid`, `--config`만 있다. 나머지는 환경 파일에 있다.
  - listen(bind/listen)과 serve(accept와 패킷 처리)를 분리했다.
  - `.clang-format`을 추가했다.
  - accept가 실패하면 100 ms 쉬고 다시 시도한다.
- 검증한 플랫폼:
  - Windows: MSVC. CMake와 VS 솔루션 둘 다.
  - Linux: WSL2 Ubuntu 22.04, g++ 11.4, CMake 3.22.
  - macOS: 27.0 arm64, Apple clang 21, CMake 3.31.
- 이 변경 뒤 세 플랫폼에서 빌드와 테스트를 검증: Windows와 Linux 2026-10-02, macOS 2026-10-06.
  - Windows와 Linux에서 Ctrl+C/SIGINT로 서버가 깨끗하게 멈춘다.
  - macOS에서 종료 코드 1(잘못된 설정), 0(정상 정지), 2(사용 중인 포트)를 확인했다.
- `v1.0.0`(2026-12-22):
  - GitHub Actions가 세 OS에서 통과했다.
  - Windows 로컬: CMake와 VS 솔루션, `smoke_test` 연속 20회, 세션 100개의 `DummyClient`.
  - accept 실패 경로는 Windows에서만, 임시 빌드에 오류를 주입해 확인했다. 5번 실패한 뒤 다시 accept했고,
    accept가 계속 실패하는 중에도 `stop()`이 돌아왔다.
- `listen_config.backlog`와 `max_sessions`(2026-12-23): 테스트 4개가 다음에서 통과했다.
  - Windows: CMake, 그리고 VS 솔루션 Debug와 Release.
  - Linux(WSL2): `ulimit -n 256`에서도.
  - macOS: 기본 한도(`kern.ipc.somaxconn` 128, `ulimit -n` 256)에서, 그리고 `smoke_test` 연속 20회.
- 채팅방과 방 목록(2026-12-25, 새 메시지, 기존 바이트는 그대로): Windows, Linux, macOS에서 검증했다.
  - Windows: CMake와 VS 솔루션의 Debug와 Release, 경고 0개, 테스트 4개. CMake Debug와 VS Release에서 `smoke_test`
    50번 연속. `NetworkClient`의 `/rooms`, `/join`, `/leave`와 방 5개에 세션 100개를 둔 `DummyClient`.
  - Linux(WSL2): `linux`와 `linux-release`, 테스트 4개. `smoke_test` 50번(Release)과 20번(Debug).
  - macOS: `macos`와 `macos-release`, 경고 0개, 테스트 4개. `smoke_test` 20번(Release)과 10번(Debug). 방 5개에
    세션 200개를 둔 `DummyClient`, 모두 연결 유지. `NetworkClient`의 `/join`, `/rooms`, `/leave`.
- 2a단계(2026-12-27): `ChatServer`가 `GatewayServer` 뒤의 wirecore 뒷단에서 LOBBY 서비스를 한다.
  `contract_single_test`와 `contract_gateway_test`가 LOBBY 계약 하나를 두 서버에 돌린다. WSL2에서 측정했다
  (`docs/benchmark.ko.md`).
- 와이어 변경 뒤(Windows와 Linux 2026-09-20, macOS 2026-09-22) 각 OS에서 다음도 돌렸다:
  - `smoke_test` 연속 20회.
  - 세션 100개의 `DummyClient`.
  - 그 OS의 서버에 Windows `NetworkClient`와 `DummyClient`로 접속, 한국어 이름과 채팅.
- GitHub Actions가 문서 말고 다른 것이 바뀐 공개 `master` push마다 세 OS에서 빌드하고 테스트한다(2026-12-09부터).
- 예정된 클라이언트: 순수 C++(있음), Godot, 어쩌면 Unity. Godot/cocos2d-x 클라이언트는 아직 없다.

## 개요

standalone asio 1.38.2 + C++20 코루틴 위의 TCP 채팅 서버와 클라이언트 둘.
프로토콜은 protobuf 본문을 담는 LPN 프레이밍이다(`docs/protocol.ko.md`).
소스 안의 로그 문자열은 영어다.

strandwire의 프로젝트(빌드 타깃)는 15개다. 그 밖의 폴더와 파일:

- `common/lpn/` - 와이어 프로토콜 구현. header-only라서 자기 프로젝트가 없다.
  CMake: INTERFACE 타깃 `netsys_common`. VS: `ServerLib`의 `common\lpn` 필터.
- `common/`의 나머지 헤더:
  - `server_define.h` - 와이어와 무관한 상수(`LISTEN_PORT`, `INVALID_ID`).
  - `utf8.h` - 엄격한 UTF-8 검증.
  - `error_text.h` - 로케일과 무관한 `std::error_code`의 영어 설명.
  - `console.h` - 콘솔 UTF-8 입출력 헬퍼와 ESC 키 감시. `main.cpp` 파일에서만 include한다.
  - `os_limits.h` - OS가 서버에 거는 한도(listen 큐 상한). 플랫폼 분기는 `console.h` 말고는 여기뿐이다.
- `strandwire.sln`, `strandwire.props`, `strandwire.config.props` - 손으로 관리하는 VS 솔루션과 공유 속성 시트.
- `tools/publish_public.sh` - 공개 저장소용 `public-en` 브랜치를 만든다.
- `tools/bench.sh` - 스레드 수 × 세션 수 × 클라이언트 프로세스 수 조합마다 `NetworkServer`와 `DummyClient`를 돌려
  Markdown 표를 출력한다(`docs/benchmark.ko.md`).
- `tools/bench_gateway.sh` - `GatewayServer`와 그 뒷단(`EchoServer` 또는 `ChatServer`)에 같은 일을 한다.
- `.github/workflows/ci.yml` - 세 OS에서 GitHub Actions 빌드와 테스트(`docs/build.ko.md`, "GitHub Actions").
- `third_party/wirecore` - git 서브모듈 하나. 공용 서버 코드와 third-party 라이브러리를 담는다. VS 솔루션용
  설치 스크립트는 그 `tools/`에 있다.
  - `third_party/asio` - 헤더는 `include/`.
  - `third_party/protobuf` - 태그 `v3.21.12`.
  - `third_party/spdlog` - 태그 `v1.17.0`, header-only로 사용.
  - `third_party/libzmq` - 태그 `v4.3.5`.
- `docs/protocol.ko.md` - **프로토콜의 기준 문서.** 바이트 배치, 상수, 메시지와 msgid, 에러 코드, 흐름, 바이트 예시,
  다른 언어로 클라이언트를 쓸 때의 체크리스트(1-12절), 설계 결정과 변경 가이드(13-16절).
  `wire_test`의 `test_documented_examples`가 예시를 구현과 대조한다.
  프로토콜이 바뀌면 이 문서와 그 테스트를 함께 고친다.
- `docs/specs/2026-09-17-asio-cmake-migration-design.ko.md` - asio/CMake 이식 결정, 검토한 대안(부록 A).
  5절(옛 struct 프로토콜)은 `docs/protocol.ko.md`로 대체되었다. protobuf를 빌드하는 방법은 `docs/build.ko.md`에 있다.

## 프로젝트

폴더 하나 = CMake 타깃 하나 = vcxproj 하나이고 이름이 같다. 예외는 `tests/`(실행 파일 일곱)다.

| 프로젝트 | 종류 | 폴더 | 의존 | 요약 |
|---|---|---|---|---|
| `LogLib` | 정적 lib | `LogLib/` | spdlog | spdlog 비동기 로거의 래퍼 |
| `ProtoLib` | 정적 lib | `ProtoLib/` | protobuf | `.proto` 파일과 생성 코드 |
| `ServerLib` | 정적 lib | `ServerLib/` | common, ProtoLib, LogLib | 단일 서버의 로직 전부 |
| `ChatLib` | 정적 lib | `ChatLib/` | ProtoLib, wirecore (backend) | `ChatServer`의 LOBBY 서비스 |
| `ChatServer` | 실행 파일 | `ChatServer/` | ChatLib, wirecore (common) | `GatewayServer` 뒤의 LOBBY 뒷단 |
| `NetworkServer` | 실행 파일 | `NetworkServer/` | ServerLib | 얇은 서버 실행 파일 |
| `NetworkClient` | 실행 파일 | `NetworkClient/` | ProtoLib, wirecore (common, lpn, logging) | 대화형 콘솔 채팅 클라이언트 |
| `DummyClient` | 실행 파일 | `DummyClient/` | ProtoLib, wirecore (common, lpn, logging) | 부하 테스트 클라이언트 |
| `wire_test` | 테스트 | `tests/` | common, ProtoLib | 바이트 단위 와이어 형식 테스트 |
| `smoke_test` | 테스트 | `tests/` | ServerLib | 인프로세스 종단 간 서버 테스트 |
| `app_test` | 테스트 | `tests/` | ServerLib | 설정 로딩과 시작 단계 |
| `dummy_client_test` | 테스트 | `tests/` | wirecore (common, lpn, testing) | DummyClient 옵션, echo 페이로드, 방 |
| `chat_test` | 테스트 | `tests/` | ChatLib, wirecore (gateway, testing) | gateway 뒤의 `ChatLib`, 한 프로세스 |
| `load_test` | 테스트 | `tests/` | ChatLib, wirecore (gateway, testing) | 같은 쌍에 부하와 잘못된 사용: 읽지 않는 클라이언트, 40개의 동시 채팅, 쓰는 중에 닫기, 임의 프레임, 한도 |
| `contract_single_test` | 테스트 | `tests/` | ServerLib, wirecore (lpn, testing) | 단일 서버의 LOBBY 계약 |
| `contract_gateway_test` | 테스트 | `tests/` | ChatLib, wirecore (gateway, testing) | gateway + `ChatServer`의 LOBBY 계약 |

### LogLib

spdlog 비동기 로거의 래퍼 `nslog::logger`.

- 패턴 `[date time.ms][module][level][thread]message`, 레벨 trace..fatal.
- 인자는 스트림으로 이어 붙인다. 형식 문자열이 없다: `server_log.info("[session ", id, "] closed: ", why)`.
- 파일 로그는 **선택이며 기본은 꺼짐.** `configuration::folder_name`이 비어 있으면 파일이 없다.
  클라이언트의 `--log-dir <folder>`, 서버 환경 파일의 `log_config.dir`이 일별 파일을 켠다.
- `logger.cpp`만 spdlog를 include한다. 로그를 쓰는 프로젝트는 spdlog의 include 경로도 컴파일 시간도 부담하지 않는다.
- 전역 레지스트리 대신 자기 스레드 풀을 쓴다.
- Windows에서는 `WriteConsoleW`로 콘솔에 쓰므로 코드 페이지와 관계없이 UTF-8 이름이 표시된다.
  옵션 매크로는 `logger.cpp` 맨 위에 있다.

접근은 모듈마다 싱글턴 매크로 하나로 한다:
`ServerLib/server_log.h`의 `server_log`, 각 클라이언트 폴더 `client_log.h`의 `client_log`.

**수명 규칙:**

- `main()`이 `start({level, module name, folder})`를 부르고, 반환하기 전에 `stop()`을 부른다.
  정적 소멸 중에는 spdlog 내부 정적 객체가 이미 사라졌을 수 있다.
- `start()` 전이나 `stop()` 뒤의 로그는 조용히 버려진다.
- `start`/`stop`은 워커 스레드가 시작되기 전과 join된 뒤에만 부른다.

### ProtoLib

`.proto` 파일(`chat.proto`, `error_code.proto`, `lobby_config.proto`, `chat_config.proto`)과 protoc 생성 코드의 정적 라이브러리.

- 생성 코드는 커밋하지 않는다. CMake는 `<build>/ProtoLib/gen`, VS는 `build\vs\gen`에 둔다.
- 사용하는 쪽은 `#include "chat.pb.h"`라고 쓴다.
- 패키지와 메시지 이름이 msgid를 결정한다. **이름을 바꾸면 와이어 계약이 바뀐다.**
- `.proto` 규약(`docs/protocol.ko.md` 8절):
  - proto2, 소문자 snake_case, 접미사 `_req`/`_res`/`_noti`.
  - 응답의 첫 필드는 `required int32 error_code_ = 1`.
  - 에러 코드는 도메인별로 100 단위 범위(1-99 시스템, 100- 인증, 200- 로비 ...).
- `.proto`를 추가하면 `ProtoLib/CMakeLists.txt`의 `NETSYS_PROTO_FILES`, `ProtoLib.vcxproj`의
  `CustomBuild`/`ClCompile`, `.filters`도 고친다.

### ServerLib

서버 로직 전부. 서버 기능은 거의 항상 여기서 바뀐다. 자세한 내용은 "설계".

- `server_app` - 프로세스를 단계로: config -> logger -> connections -> assets -> listen -> serve. 역순 해체.
- `server_config` - 설정: 명령줄의 정체성, JSON 파일의 환경, 검증, `describe()`.
- `server` - acceptor, 워커 스레드, start/stop, `server_options`.
- `shard` - 워커 스레드 하나의 `io_context`와 그 위의 세션들: 맡은 방, 여기 사는 방 멤버, 쓰기 flush.
- `session` - 연결 하나: 수신 코루틴, 송신 큐와 쓰기, 터널 표, 타임아웃 워치독.
- `session_manager` - 샤드들, 방 입장/퇴장/전송, 세션 수, id 할당.
- `lobby_service` - LOBBY 터널의 메시지 핸들러.

`smoke_test`가 같은 프로세스에서 서버를 돌릴 수 있도록 라이브러리로 두었다. 사용하는 쪽: `NetworkServer`와 `smoke_test`.

### NetworkServer

서버 실행 파일. `main.cpp` 하나뿐이며 콘솔(UTF-8 출력, ESC 감시)을 `server_app`에 연결한다.
프로세스 시작부터 "server ready"까지의 모든 것은 `ServerLib/server_app.h`에 있다.

**시작 단계**는 순서대로이며 `server_app`의 생명주기 메서드로 묶인다. 첫 실패에서 순서가 멈추고, 올라온 단계만
역순으로 내린다. 모든 단계가 올라오기 전에는 아무것도 accept하지 않는다.
시작, 실패, 정지의 시퀀스 다이어그램: `docs/startup.ko.md`.

| 메서드 | # | 단계 | 하는 일 | 실패 |
|---|---|---|---|---|
| `pre_init_instance` | 1 | config | `main()`이 `load_config`로 읽은 설정(명령줄의 정체성, `--config` 파일의 환경, 검증됨)을 받아 출력 | false 반환 |
| | 2 | logger | 읽은 로그 설정으로 `server_log.start()`. 이후 모든 단계가 로그를 쓸 수 있다 | stderr에 메시지, false 반환 |
| `init_instance` | 3 | connections | `add_connection()`으로 추가한 `server_component`(DB, 캐시, 디스커버리). 지금은 비어 있음 | 올라온 컴포넌트를 내림 |
| | 4 | assets | `add_asset()`으로 추가한 `server_component`(서비스 전에 읽는 데이터). 지금은 비어 있음 | 같음 |
| | 5 | listen | `server` 생성, 핸들러 등록, bind/listen. 이후 OS가 핸드셰이크를 완료하지만 accept도 읽기도 하지 않음 | fatal 로그, false 반환 |
| `start` | 6 | serve | (나중에: 다른 서버에 연결.) accept 루프와 워커 스레드. 이때부터 패킷을 처리 | fatal 로그, false 반환 |

`stop()`은 정지를 요청하고, `wait()`는 서버가 멈출 때까지 막고, `exit_instance()`는 같은 목록을 거꾸로 돈다:
serve -> listen -> assets -> connections -> logger. `server_app::trace()`는 테스트용으로 `up:`/`fail:`/`down:`
항목을 기록한다. `listening()`은 5단계부터, `serving()`은 6단계부터 true다.

나눈 이유: **`start()` 전에는 클라이언트가 접속할 수는 있지만 패킷은 처리되지 않는다.** 보낸 바이트는 커널에서
기다리다가 serve 단계가 올라오면 읽힌다(`smoke_test`의 `test_listen_before_start`).

**로거 시작부터 `server ready`까지 모두 로그에 남는다.** 각 단계는 `phase 'X' up (N ms)`를, 각 생명주기 메서드는
true를 돌려줄 때 `<method> success`를 남긴다(마지막은 `start success: server ready`). 실패하면 단계가 자기 이유를
남기고, 그다음 fatal 한 줄 `<method> failed at phase 'X' after N ms: start-up aborted, tearing down`을 남긴 뒤
해체가 로거를 내린다. `server stopped`는 serve 단계가 내려갈 때 남으므로 기동에 실패한 실행에는 나오지 않는다.

`main()`이 직접 설정을 읽고(`load_config`, `config_error`는 메시지와 usage를 stderr에 출력), `pre_init_instance`,
`init_instance`, `start`를 세 문장으로 따로 부른다. 각 실패는 stderr에 한 줄을 쓰고 자기 코드로 끝나므로 스크립트나
서비스 관리자가 구분할 수 있다:

| 종료 코드 | 단계 | 뜻 |
|---|---|---|
| 0 | - | 정상 종료 |
| 1 | `load_config`, `pre_init_instance` | 설정이 잘못되었거나 로거가 뜨지 않음 |
| 2 | `init_instance` | 연결, 에셋, listen 소켓 중 하나가 올라오지 않음 |
| 3 | `start` | 서비스를 시작하지 못함 |

코드는 작은 양수다. 종료 상태는 POSIX에서 8비트, Windows에서 부호 없는 32비트라서 음수 코드는 255나
4294967295로 보인다.

**로거 수명 밖의 콘솔 줄.** 로거는 2단계의 up과 down 사이에만 존재한다. 그 전의 줄(설정, phase 'config' up)과 그
뒤의 줄(phase 'logger'와 'config' down, `exited with code 0`)은 stdout으로, 오류는 stderr로 가며 모두
`[NetworkServer]` 접두어가 붙는다. `server_app.cpp`의 `note()`/`note_error()`가 `server_log.running()`이면 로거를,
아니면 콘솔을 고른다. `ServerLib`에서 허용되는 유일한 콘솔 출력이다.

**설정** (`ServerLib/server_config.h`). 명령줄은 이 인스턴스가 누구이고 환경 파일이 어디 있는지를 말한다. 파일은
나머지 전부를 담는다. 둘은 겹치지 않으므로 우선순위가 없다.

명령줄(`parse_command_line`):

| 옵션 | 기본값 | 유효 범위 |
|---|---|---|
| `--ip <address>` | `0.0.0.0` (모든 인터페이스) | listen할 IPv4 또는 IPv6 주소 |
| `--sid d.i.t.id` | `0.0.11.1` | `domain.idc.type.id` |
| `--config <file>` | 없음(전부 기본값) | protobuf `JsonStringToMessage`로 파싱하는 JSON. 모르는 키는 오류 |

환경 파일(스키마 `ProtoLib/lobby_config.proto`, 패키지 `config`). 루트 메시지 `lobby_config`는 관심사마다 섹션
하나를 가지므로 JSON은 `{ "log_config": {...}, "listen_config": {...}, "room_config": {...} }` 모양이다:

| 키 | 기본값 | 유효 범위 |
|---|---|---|
| `listen_config.port` | 10000 | 0..65535 (0 = 임시 포트, 테스트용) |
| `listen_config.threads` | CPU 코어 수 | 1..1024 |
| `listen_config.session_timeout_ms` | 5000 | >= 1 |
| `listen_config.backlog` | 1024 | 1..65535. OS 한도보다 크면 서버는 시작을 거부한다(종료 코드 2) |
| `listen_config.max_sessions` | 1000 | 1..1000000. `ulimit -n`에서 64를 뺀 값보다 크면 서버는 시작을 거부한다(종료 코드 2) |
| `room_config.max_members` | 300 | 1..65535. 넘는 입장은 `ROOM_FULL`을 받는다 |
| `log_config.level` | info | trace..fatal, off |
| `log_config.dir` | 없음(파일 로그 꺼짐) | 폴더 |
| `log_config.console` | true | `false`면 콘솔 싱크를 끈다(테스트, 서비스) |

- 없는 옵션이나 키는 기본값을 유지한다(proto2 `has_*`).
- 잘못된 값은 양쪽 모두에서 한 번에 보고된다.
- **서버마다 스키마 파일 하나: `<server>_config.proto`.** 이 서버는 LOBBY라서 `lobby_config.proto`다.
  모든 서버가 공유하는 섹션(`log_config`, `listen_config`)은 두 번째 서버가 생길 때 `base_config.proto`(이름 미정)로
  옮기고 서버 파일이 `import`한다. 서버 전용 섹션은 생기는 대로 루트 메시지에 붙인다. 지금 LOBBY에는 없다.
- `NetworkServer/lobby_config.example.json`이 템플릿이다. 로컬 사본 `NetworkServer/lobby_config.json`은 gitignore되어 있다.
- **깨끗하게 멈추는 길은 셋이고 모두 `server::stop()`으로 모인다.**
  - 콘솔의 ESC. `console::key_watcher`. stdin이 대화형 콘솔일 때만 동작한다.
  - Ctrl+C, SIGTERM. 라이브러리의 `signal_set`이 받는다.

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

부하 테스트 클라이언트. 자동 테스트는 동시성이나 브로드캐스트 부하를 덮지 않는다. 서버의 스레딩이나 송신 경로를
바꾼 뒤에는 이것으로 확인한다.

- 단일 스레드 `io_context` 위의 세션 N개.
- 세션마다: 터널 열기 → `UserName<n>`으로 로그인 → 0..interval-1 ms 임의 지연 → 반복:
  1. 1..`--rooms` 중 직전 방이 아닌 임의의 방에 들어간다. `ROOM_FULL`이면 한 주기 기다리고 다른 방을 고른다.
  2. 주기마다 한 줄씩 `--chats-per-room`줄을 채팅한다.
  3. 마지막 줄의 되돌림이 오도록 한 주기 기다린 뒤 나간다.
- 하트비트도 보낸다.
- 채팅 줄은 `#<seq>`로 끝난다. 세션이 자기 줄을 되돌려 받으면(자기 이름과 대기 중인 `<seq>`를 담은 `chat_noti`)
  그 왕복 시간이 지연 표본 하나다. 와이어는 바뀌지 않는다.
- 옵션: `--ip --port --session --duration --interval-ms`(기본 1000) `--first-index`(기본 1001)
  `--rooms`(기본 10) `--chats-per-room`(기본 10) `--room-size`(기본 0) `--mode chat|echo|idle`(기본 chat)
  `--window`(기본 1) `--payload-bytes`(기본 32) `--bind-ip` `--log-level` `--log-dir`.
- N > 0인 `--room-size N`: 세션마다 `(<n> - first-index) / N + 1` 방에 한 번 들어가 거기서 계속 채팅한다.
  `--rooms`와 `--chats-per-room`은 무시한다.
- `--mode echo`는 채팅 대신 시각을 담은 DATA를 보내고, `--mode idle`은 하트비트만 보낸다. DATA를 되돌려 주는 서버,
  예를 들어 `GatewayServer` 뒤의 wirecore `EchoServer`가 필요하다(`tools/bench_gateway.sh`).
- `--rooms 0`은 입장 없이 채팅한다. 방이 없는 `bench/`의 서버들을 위한 것이다. NetworkServer는 `NOT_IN_ROOM`으로
  답한다. `--chats-per-room 0`은 첫 방에서 나가지 않는다.
- `--first-index`는 `UserName<n>`의 첫 `<n>`이다. 한 서버에 프로세스 여러 개를 붙이면 범위가 겹치지 않아야 한다.
- `--duration`(초) 0이면 영원히 돈다. 아니면 그 시간 뒤에 통계 한 줄을 출력하고 끝난다:
  `sessions logged_in connected chats_received throughput_msg_per_s latency_p50_ms latency_p99_ms latency_samples
  rooms_joined room_full member_notis` (`key=value`, `tools/bench.sh`가 파싱한다).
  - `room_full`은 `ROOM_FULL`을 받은 입장 수, `member_notis`는 받은 `room_member_noti` 수다.
  - `connected`는 끝날 때 아직 열린 세션 수다. `logged_in`보다 작으면 서버가 일부를 닫았다는 뜻이다.
  - `throughput_msg_per_s`는 연결과 로그인 구간을 포함한 전체 실행 시간 동안의 `chats_received`이다.
  - 지연 백분위수는 모든 표본에 대한 nearest-rank이며, 표본이 없으면 0이다.
- 모든 세션이 로그인했으면 종료 코드 0. 스크립트의 합격/불합격 판정에 쓸 수 있다.
- 프로세스 하나는 스레드 하나에 동기 쓰기다. 초당 약 10만 건 넘게 받으면 서버보다 먼저 병목이 될 수 있다.
  `tools/bench.sh --clients`로 부하를 나눈다(`docs/benchmark.ko.md`).

### wire_test

서버 없이 도는 단위 테스트. **기대 바이트열이 곧 와이어 계약이다.**
`common/lpn/`을 건드린 뒤 가장 먼저 돌린다. 기대값은 와이어를 의도적으로 바꿀 때만 고친다.
프레임워크 없이 `CHECK` 매크로뿐이다(실패하면 위치를 출력하고 코드 1로 끝난다).

확인 항목:

- big-endian 헬퍼.
- sid 조립/분해/텍스트/파싱.
- 공개된 FNV-1a 32비트 테스트 벡터 셋.
- 골든 패킷 셋의 전체 바이트열: NOOP 하트비트, LOBBY anycast CONNECT, `chat.login_req`를 담은 DATA.
- `docs/protocol.ko.md` 11절의 바이트 예시 16개와 8절의 msgid 값 12개(`test_documented_examples`).
- 디코드 거부: 짧은 터널 패킷, 터널 id ≥ 32, 헤더보다 짧은 것.
- `read_frame`이 너무 큰 프레임을 거부하는 것.
- 루프백 왕복.
- 디스패처 결과 다섯 가지와 중복 등록 예외.
- 퍼징(`test_fuzz`). 시드가 고정이라 모든 플랫폼이 같은 입력을 돌린다:
  - 임의 본문 20,000개에 `decode_body`: 각각 프레임이나 `protocol_error`로 끝난다. 디코드된 프레임은 같은 바이트로
    다시 인코드된다.
  - 변형한 메시지와 잡음 20,000개에 `dispatch`: 각각 `dispatch_result`로 끝나고, 다섯 가지가 모두 나온다.
- `utf8::is_valid`: UTF-8 한국어와 4바이트 문자는 통과. CP949 바이트, 잘린 시퀀스, overlong 형식, 서로게이트는 실패.

### smoke_test

실제 서버를 띄우고 실제 TCP 소켓으로 접속하는 종단 간 테스트. 서버 로직을 바꾼 뒤 가장 먼저 돌린다.

- `ServerLib`를 링크해 같은 프로세스에서 포트 0(임시)으로 서버를 띄운다.
- 시나리오 코루틴은 메인 스레드의 별도 `io_context`에서 돈다.
- 서버에 직접 묻는 것은 `session_count()`뿐이다. 나머지는 모두 소켓을 거친다.
- `main()`이 `server_log`를 콘솔 전용으로 켜므로 실패한 실행에서 서버가 본 것이 보인다.
- VS에서 시작 프로젝트로 두고 F5를 누르면 한 프로세스에서 서버 코드를 디버그할 수 있다.

`test_main_flow`:

- 닫힌 터널에 DATA → FAILED.
- 서비스하지 않는 터널(REGION)에 CONNECT → FAILED.
- LOBBY anycast CONNECT → sid `0.0.11.1`로 수락.
- 로그인 전 채팅 → `chat_res{NOT_LOGGED_IN}`.
- 빈 이름 → `INVALID_NAME`.
- 클라이언트 둘이 다른 id로 로그인.
- 중복 로그인 → `ALREADY_LOGGED_IN`.
- 방 밖의 채팅 → `chat_res{NOT_IN_ROOM}`.
- 둘 다 방 1에 들어간다. 먼저 들어간 쪽이 두 번째에 대한 `room_member_noti`를 받는다.
- 채팅 → 보낸 쪽은 `chat_res` 다음 `chat_noti`, 다른 클라이언트는 `chat_noti`.
- UTF-8 한국어 채팅이 그대로 방에 닿는다.
- CP949 바이트는 `INVALID_TEXT`로 거부되고 방에 보내지 않는다.
  여기서 protobuf가 찍는 `invalid UTF-8` 한 줄은 예상된 것이다.
- NOOP/PING 하트비트 응답.
- 모르는 msgid와 모르는 패킷 타입(`type_` 0x7F)은 연결을 유지한다.
- DISCONNECT 뒤의 DATA → FAILED.
- 깨진 프레임(sid를 담기에 너무 짧은 CONNECT) → 연결 종료.
- 소켓을 닫으면 → 세션 수가 줄어든다.

`test_rooms`: 4스레드, 상한 3, 클라이언트 다섯. 방 7과 8은 맡은 샤드가 다르다.

- 로그인 전: `join_room_req`, `leave_room_req`, `room_list_req` → `NOT_LOGGED_IN`.
- 로그인 뒤 아직 방이 없으면: 빈 목록과 `max_members` 3.
- `room_id` 0과 -5 → `INVALID_ROOM`. 방 밖의 퇴장과 채팅 → `NOT_IN_ROOM`. 두 번째 입장 → `ALREADY_IN_ROOM`.
- 셋이 방 7에 인원 1, 2, 3으로 들어간다. 먼저 있던 멤버마다 `room_member_noti`를 받는다. 넷째 → `ROOM_FULL`.
- 방 7의 채팅은 그 멤버 셋에게 닿고 방 8의 누구에게도 닿지 않는다. 반대도 같다.
- 방 목록은 두 맡은 샤드를 모은다: `7:3 8:2`, 이 순서다. 마지막 멤버가 나가면 방 8은 목록에서 빠진다.
- `leave_room_req`: 다른 멤버들이 `room_member_noti{joined=false}`를 받는다. 그 뒤 채팅은 남은 멤버에게만 닿는다.
- 끊긴 연결은 방에서 나가고 자리를 비운다. 비었다가 다시 들어간 방의 인원은 1이다.
- LOBBY 터널의 DISCONNECT는 방에서 나간다.

`test_close_during_write`: 회귀 테스트. 서버가 세션을 닫는 것과 아직 전송 중인 응답 사이의 경쟁을 100번
일으킨다. "세션 생명주기"의 송신 큐 규칙 참고.

`test_timeout`: 타임아웃 300 ms의 서버. 하트비트가 오가는 동안 연결이 유지되고, 멈추면 끊긴다.

`test_listen_before_start`: `init_instance()`만 한 뒤 클라이언트가 접속해 하트비트를 보낸다. 300 ms 뒤에도 세션
수는 0이다. `start()` 뒤에 대기하던 연결이 accept되고 하트비트에 응답한다.

`test_send_queue_overflow`: 읽기를 멈춘 클라이언트(수신 버퍼 4 KiB)는 OS의 소켓 버퍼에 따라 32 KiB 줄 40-90개 뒤에
`send queue overflow`로 닫힌다. 보내는 쪽은 답을 받지 못한 줄을 최대 8개로 두며, 연결을 유지하고 모든 `chat_res`를 받는다. 둘 다 방 1에 있다.

`test_broadcast_load`: 4스레드, 방 1의 클라이언트 40개가 25줄씩 한꺼번에 보낸다. 모든 클라이언트가 `chat_noti` 1000개를
모두 받고, 송신자마다 순서대로 받는다. "세션 생명주기"의 송신 큐 수정 둘을 찾았다: 큐가 찼을 때의 쓰기(없으면
Linux Release 50번 중 24번 실패)와 바이트 한도(Windows Debug 50번 중 9번).

`test_fuzz_frames`: 연결 150개가 각각 임의 프레임 1-12개(고정 시드)를 보내고 마지막에 하트비트를 보낸다. 대부분은
프레임 경계가 맞고 정의된 type, 32 근처의 터널 id, 알려진 msgid를 갖는다. 가끔은 날것의 잡음이다. 각 연결은 응답을
받거나 닫힌다. 그 뒤 정상 클라이언트가 로그인하고, 방에 들어가 채팅한다. 그동안 protobuf 로그를 끈다.

### app_test

`server_config`와 `server_app`의 테스트. 임시 포트 listen 외에는 소켓이 없다. 로거는 레벨 off로 돈다.

- 기본값. 명령줄의 정체성과 파일의 환경. 모르는 키(파일 안의 `sid` 포함), 잘못된 값, 빠진 값, 모르는 옵션
  (`--port` 포함), 깨진 JSON은 값 이름과 함께 거부. 양쪽의 모든 문제를 함께 보고.
- 전체 생명주기 trace: `up:` config, logger, connection, connections, asset, assets, listen, serve, 그다음 `down:`
  역순. `init_instance`와 `start` 사이에는 `listening()`이면서 `serving()`은 아님.
- 실패하는 연결이나 에셋: 뒤 단계는 실행되지 않고, 올라온 컴포넌트는 역순으로 내려가며, 앱은 listen하지 않는다.
  뜨지 못하는 로거(일반 파일 아래의 로그 폴더)는 `pre_init_instance`를 실패시킨다.
  명령줄에서 읽은 설정은 그대로 앱에 도달한다.

멈춤 방지:

- 세션 수 확인은 10 ms마다 최대 5초 폴링한다.
- 클라이언트 이벤트 루프는 `run_for`로 제한한다.
- CTest 타임아웃 60초.

덮지 않는 것: 지속 부하(→ `DummyClient`), accept 실패.

참고: 세션 수 폴링은 코루틴 안에서 스레드를 재우므로 그동안 클라이언트 이벤트 루프가 멈춘다.
기다리는 동안 계속 받아야 하는 경우는 타이머 기반 `sleep_for` 코루틴을 쓴다.

## 두 프로세스: gateway + ChatServer

`NetworkServer`와 같은 채팅 서비스를 wirecore의 core 위에서 돌린다. 클라이언트에게는 차이가 없다.

```
client -- TCP, LPN --> GatewayServer -- ZeroMQ link --> ChatServer
```

| 프로세스 | 출처 | 하는 일 |
|---|---|---|
| `GatewayServer` | wirecore | 클라이언트 연결, 프레이밍, 하트비트, 송신 큐 한도. 터널 DATA를 link로 넘긴다 |
| `ChatServer` | `ChatServer/`, `ChatLib/` | 로그인, 채팅, 방, 방 목록(`docs/protocol.ko.md` 8절). `bind_port`에서 받는다 |

```
ChatServer    --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer/chat_config.example.json
GatewayServer --ip 127.0.0.1 --sid 0.0.2.1  --config <gateway config file>
```

- gateway 설정이 뒷단을 적는다: `"backends":[{"sid":"0.0.11.1","endpoint":"tcp://127.0.0.1:19200"}]`.
- gateway의 키와 link는 wirecore의 `docs/architecture.ko.md`에 있다.

| `chat_config` 키 | 뜻 | 기본값 |
|---|---|---|
| `log`, `link`, `session_timeout_ms`, `threads` | wirecore의 `EchoServer`와 같다 | wirecore의 값 |
| `bind_port` | link 포트, 필수 | - |
| `room.max_members` | 방 인원 한도, 1..65535 | 300 |
| `linger_ms` | 터널이 닫힌 뒤 세션이 남는 시간. 0은 끔 | 30000 |

세션과 방:

- 세션은 LOBBY 터널 하나다: (gateway sid, tunnel, ctx). ctx는 gateway에서 클라이언트 연결을 가리킨다.
- 세션은 `ChatServer`의 샤드 하나에 산다. 그 키의 해시로 고른다.
- 방은 샤드 `room_id % threads`가 맡는다. 맡은 샤드만 멤버 목록을 가지므로 입장, 퇴장, 줄의 순서가 거기서 정해진다.
  다른 샤드는 자기 멤버만 가진다.
- 줄은 맡은 샤드에서 멤버가 있는 샤드마다 post 하나로 간다. 그 샤드들은 멤버가 있는 gateway마다 MULTICAST 레코드
  하나를 ctx 오름차순으로 보낸다.
- 그래서 줄 하나의 비용은 인원과 관계없이 많아야 샤드 수 × gateway 수 레코드다.

순서: **한 세션으로 가는 모든 레코드는 그 세션의 샤드가 보낸다.** 그래서 단일 서버와 같이:

- `chat_res`가 보낸 쪽 자신의 `chat_noti`보다 먼저 온다.
- 방의 메시지는 `join_room_res` 전에도, `leave_room_res` 뒤에도 오지 않는다.
- 모든 멤버가 방의 메시지를 같은 순서로 본다.

linger:

- LOBBY 터널의 DISCONNECT는 세션을 detach한다. 방에서는 바로 나가고, 다른 멤버는
  `room_member_noti{joined=false}`를 받는다.
- `linger_ms` 안에 같은 연결에서 CONNECT하면 다시 붙는다. 로그인은 남고 방에는 없다.
- 시간이 끝나면 세션이 닫히고 로그인이 사라진다.
- 새 연결은 새 ctx이므로 새 세션이다.

link 과부하 한계:

- 양쪽은 상대에게 갈 메시지를 많아야 `link.sndhwm`개(기본 10000) 쌓는다. 하나는 256 KiB까지다. 합해서 약 2.5 GiB다.
- 그것을 넘는 송신은 거부되고, 보낸 쪽은 상대가 죽었다고 선언한다. `send refused`를 로그에 남긴다.
- gateway가 그만큼 밀리면 `ChatServer`는 그 gateway의 모든 세션을 버린다. 그러면 gateway는 침묵을 보고 그 세션들의
  LOBBY 터널을 닫는다.
- 죽은 상대에게 가라고 샤드가 넘긴 묶음은 link stats 줄의 `dropped_batches`에 센다.
- 단일 서버는 너무 느리게 읽는 클라이언트만 닫는다. gateway도 송신 큐 한도로 그렇게 한다.

## 기원

- zeliard/EasyGameServer(MIT, 2013)를 줄여 다시 쓴 것. 고지는 `NOTICE`에 있다.
- 2020, 첫 버전: WinSock2 overlapped I/O + APC 서버.
- 2026-09-17: asio + CMake로 완전히 다시 씀.
- 2026-09-19: struct memcpy 프로토콜을 LPN 프레이밍 + protobuf로 교체.
- 2026-09-20: 중복 길이 필드 제거, `type_`를 값 하나당 연산 하나로 평탄화.
- DummyClient의 동작(로그인 뒤 매초 채팅, `UserName<n>` 이름)은 EasyGameServer에서 왔다.

## 설계

### 와이어 프로토콜 (`common/lpn/`)

프로토콜은 `docs/protocol.ko.md` 한 곳에 정의되어 있다: 패킷 배치(3절), `type_`와 하트비트 상수(4), 터널 패킷
동작(5), 서버 sid(6), msgid(7), 필드·서버 처리·msgid 값을 포함한 LOBBY 메시지(8), 에러 코드(9), 흐름(10), 바이트
예시(11). 이 절은 서버 코드가 의존하는 것만 적는다.

- 모든 다중 바이트 정수는 **big-endian**이며 바이트 단위로 조립한다. struct memcpy는 없다.
- 패킷은 `[frame_len][type_][param_]` 뒤에, 터널 패킷(`type_` 1-5)이면 `server_sid`가, DATA면 `msgid`와 protobuf
  본문이 따른다. 하트비트(`type_` 6)는 6바이트다.
  코드에서는 `lpn::is_tunnel_packet(type)` / `frame::is_tunnel()`.
- 터널 id ≥ 32면 디코더가 `protocol_error`를 던진다. 세션이 그 값으로 터널 표를 인덱싱하기 때문이다.
- **터널 id(터널 패킷의 `param_`, 0-31) = 서버 타입**: 2 GWS, 4 AUTH, 9 QUEST, 10 ITEM, 11 LOBBY,
  13 REGION, 14 AI. 이 서버는 LOBBY만 서비스한다.
- **`server_sid`**: 16비트 × 4, 텍스트 형식 `domain.idc.type.id`. `type`은 터널 id와 같다. `id` 0은 anycast.
  서버 기본값 `0.0.11.1`.
- **msgid**: 패키지를 포함한 전체 이름의 `fnv1a32`, 예: `"chat.login_req"`. 기본 protoc를 쓰며 런타임이 알려 주는
  이름을 등록 시점에 해시하므로 손으로 관리하는 id 표가 없고, 이름을 바꾼 메시지는 바로 "unknown msgid"로 드러난다.
- **흐름**: TCP 접속 → CONNECT(LOBBY, anycast `0.0.11.0`) → 서버의 CONNECT(`0.0.11.1`) →
  `login_req`/`login_res` → `join_room_req`/`join_room_res` → `chat_req` → `chat_res` + 방에 `chat_noti`.
  클라이언트는 3초마다 NOOPREQ를 보낸다.
  서버는 패킷이 5초간 없으면 연결을 끊는다.

**모든 문자열은 UTF-8이다.** protobuf `string` 필드의 규칙이다.

- proto2에서 protobuf는 잘못된 문자열을 오류 로그만 남기고 통과시키므로, 서버가 `utf8::is_valid`로 검증해 거부한다.
- Windows 콘솔은 입력을 현재 코드 페이지(한국어 시스템은 CP949)로 전달한다. `NetworkClient`는 이 헬퍼로 변환한다:
  - `console::read_line` - 콘솔이면 `ReadConsoleW` → UTF-8, 파이프면 그대로 통과.
  - `console::arg_to_utf8` - 명령줄 인자.
  - `console::init_utf8_output` - 콘솔 출력 코드 페이지를 UTF-8로 바꾸고 종료 시 되돌린다.
- 콘솔 **입력** 코드 페이지를 UTF-8로 바꾸는 방법은 쓰지 않는다. 오래된 conhost가 한국어를 NUL로 전달한다.
- 사람 입력이나 이름을 다루는 새 실행 파일은 같은 헬퍼를 쓴다.

와이어 상수는 `common/lpn/wire.h`에만, 바이트 배치는 `common/lpn/frame.h`에만 있다. 와이어를 바꾸거나 메시지를
추가하는 법은 아래 "변경 절차"에 있다.

### `common/lpn/`의 파일

| 파일 | 책임 |
|---|---|
| `wire.h` | 모든 와이어 상수, 하트비트 주기와 타임아웃, `MAX_FRAME_SIZE`(1 MiB), big-endian `put_*`/`get_*` |
| `sid.h` | `lpn::sid` 조립/분해/텍스트/파싱, anycast 판정 |
| `frame.h` | `lpn::frame`, `make_tunnel`, `make_heartbeat`, `encode`, `decode_body`. 깨진 프레임은 `protocol_error`를 던짐 |
| `msgid.h` | `fnv1a32`, `msgid_of<M>()`, `encode_message`(msgid + 본문) |
| `frame_io.h` | asio 코루틴 `read_frame`(할당 전 크기 검사), `async_write_frame`, 동기 `write_frame`, `shared_buffer` |
| `dispatcher.h` | `message_dispatcher<Ctx>`. 함수 포인터 하나를 등록하면 시그니처에서 메시지 타입과 msgid를 추론. 결과: `ok`/`too_short`/`unknown_msgid`/`parse_error`/`not_initialized` |

와이어와 무관한 구현 규칙은 `docs/protocol.ko.md` 14절에 있다: 최대 크기 강제, 모르는 msgid 로그, 닫힌 터널의
DATA에 FAILED로 응답 등.

### 서버 스레드 모델

- 샤드 `threads`개(환경 파일). 샤드는 워커 스레드 하나만 돌리는 `io_context` 하나와 그 위의 세션들이다
  (`ServerLib/shard.h`).
- accept된 소켓은 차례대로 다음 샤드로 가서 거기 머문다. 세션 멤버는 그 샤드의 스레드에서만 건드리므로
  세션에는 strand도 락도 없다.
- 샤드의 세션 map은 그 스레드에서만 만진다. 세션 수와 id 카운터는 atomic이다.
  서버 코드에는 mutex가 없다. 다른 스레드에서 post하면 asio가 내부에서 락을 잡는다.
- 방 전달: 세션마다가 아니라 멤버가 있는 샤드마다 `asio::post` 하나. 그다음 샤드가 그 터널이 열린 자기 멤버마다
  `send()`를 부른다. 인코딩된 패킷 하나(`shared_buffer`)를 모든 수신자가 공유한다. 자세한 것은 "채팅방".
- 다른 스레드에서 세션을 건드리는 것은 모두 같은 방식으로 그 샤드에 post해야 한다.
- 대가: 작업 훔치기가 없다. 바쁜 샤드는 한가한 스레드에 세션을 넘길 수 없으므로, 느린 핸들러는 그 샤드의
  모든 세션을 늦춘다.

### 채팅방 (`session_manager`, `shard`)

프로토콜 쪽(메시지, 오류, 보장)은 `docs/protocol.ko.md` 8절에 있다.

- 방마다 샤드 하나가 맡는다(`room_id % 샤드 수`). 멤버 목록과 샤드별 인원은 맡은 샤드만 가진다. 그래서 상한 검사,
  입장, 퇴장, 방의 패킷이 한 곳에서 순서가 정해진다.
- 샤드마다 `방 id → 여기 사는 멤버` 목록을 둔다. 그들에게는 그 샤드에서 그냥 호출로 전달한다.
- 입장: 세션의 샤드가 세션을 `joining`으로 표시하고 맡은 샤드에 post한다. 맡은 샤드는 상한을 검사하고, 멤버를
  넣고, 다른 멤버들에게 `room_member_noti`를 보낸다. 그다음 되돌려 post한다. 세션의 샤드가 세션을 자기 목록에 넣고
  `join_room_res`를 보낸다. 맡은 샤드가 나중에 보내는 방 패킷은 그 답 뒤에 도착한다.
- 채팅: 세션의 샤드가 인코딩된 `chat_noti`를 맡은 샤드에 post한다. 맡은 샤드는 자기 멤버에게 그냥 호출로 보내고,
  멤버가 있는 다른 샤드마다 한 번 post한다.
- 퇴장: 세션의 샤드가 먼저 자기 목록에서 세션을 뺀다. 그래서 이후의 방 패킷은 세션에 닿지 않는다. 그다음 맡은
  샤드에 post한다. 맡은 샤드가 세션을 빼고 남은 멤버들에게 `room_member_noti`를 보낸다.
- 방 목록: 세션의 샤드가 모든 샤드에 post한다. 각 샤드는 맡은 방의 (id, 인원)을 세션의 샤드로 되돌려 post한다.
  모으는 상태는 그 샤드만 만지므로 락도 atomic도 필요 없다. 마지막 답이 목록을 정렬해 `room_list_res`를
  보낸다. 그사이 세션이 닫혔거나 LOBBY 터널이 DISCONNECT됐으면 보내지 않는다. 터널이 다시 열렸어도 그렇다.
- `close()`와 LOBBY 터널의 DISCONNECT도 같은 방식으로 나가고, 진행 중인 입장도 버린다. 퇴장은 입장을 뒤따라 맡은
  샤드로 간다. 세션은 join ticket으로 버린 입장의 답을 버린다. 터널을 다시 연 뒤에도 그렇다.
- 한 줄의 비용: 맡은 샤드로 post 하나(보낸 쪽 샤드면 없음), 멤버가 있는 다른 샤드마다 post 하나, 멤버마다 큐 넣기
  하나. 인코딩은 한 번.
- 모든 샤드에 멤버가 있는 방은 한 줄마다 모든 샤드에 post한다. 방 인원을 수백 명 이하로
  (`room_config.max_members`, 기본 300) 두어 그 비용을 묶는다.

### 세션 생명주기 (`ServerLib/session.cpp`)

1. 다음 샤드로 accept → `make_shared<session>` → `manager.add` (세고, 샤드에 post: 샤드의 map에 등록 →
   `start()`).
2. `start()`가 샤드 위에서 `run()`(수신 루프)과 `watchdog()`(타임아웃) 코루틴을 띄운다.
   둘 다 `close()`까지 산다. 송신은 코루틴이 아니다(아래).
3. `run()`은 `read_frame` → `on_frame`을 반복한다. I/O 오류와 `protocol_error`는 `close(reason)`으로 모인다.

세션은 터널 표(`터널 id → 바인딩된 sid`, 크기 32, 0 = 닫힘)를 가진다. 게이트웨이를 분리하면 그쪽이 이 표를 갖는다.

- CONNECT: 터널 id와 요청한 sid의 type이 서버 sid의 type과 같고, 요청이 anycast이거나 서버 sid와 정확히 같으면
  수락. 표에 기록하고 실제 sid를 담은 CONNECT로 응답. 아니면 FAILED.
- DATA: 터널이 닫혀 있으면 FAILED. 아니면 LOBBY 디스패처에 넘긴다.
  `unknown_msgid`/`not_initialized`는 로그만 남기고 무시. `too_short`/`parse_error`는 연결을 닫는다.
- DISCONNECT: sid가 표의 값과 같을 때만 터널을 닫고 DISCONNECT로 응답. LOBBY를 닫으면 방에서 나간다.
- 하트비트: NOOPREQ → NOOPRES, PINGREQ → PINGRES.
- 받은 모든 패킷이 마지막 수신 시각을 갱신한다.

**송신 큐 규칙:**

- `send()`는 큐에 넣고, 진행 중인 쓰기가 없으면 세션을 샤드의 flush 목록에 한 번 올린다.
- 버퍼를 넣으면 큐가 `MAX_SEND_QUEUE_BYTES`(1 MiB)나 `MAX_SEND_QUEUE_FRAMES`(4096)를 넘게 될 때 연결을 닫는다
  (`send queue overflow`).
  - 바이트로 센다. 한도가 지키는 것은 메모리이기 때문이다. 프레임 개수로 세면 읽고 있는 클라이언트도 닫혔다:
    Windows에서는 쓰기 완료가 항상 post되므로, 한 샤드에 브로드캐스트가 256개 넘게 몰리면 먼저 모두 큐에 쌓였다.
    256프레임 한도에서 `test_broadcast_load`가 Windows Debug 50번 중 9번 실패했다.
  - 프레임 상한은 호출 안에서 끝나는 쓰기의 재귀를 제한한다(4096 / 64 = 쓰기 64번).
- 진행 중인 쓰기가 없는데 큐가 찼다면 flush가 아직 돌지 않았을 뿐이다. 그때 `send()`는 바로 쓰고, 그래도 큐가
  차 있을 때만 닫는다. 쓰기가 호출 안에서 끝나는 Linux와 macOS에서 일어난다.
- 샤드는 자기 `io_context`에 `flush()`를 하나 post한다. 이미 쌓인 핸들러들 뒤에 실행되므로, 함께 도착한
  브로드캐스트는 함께 나간다. 자기 스레드로의 post는 다른 스레드를 깨우지 않는다.
- `flush()`는 `start_write()`를 부른다: 큐의 버퍼를 `async_write` 한 번에 최대 `MAX_WRITE_BATCH`(64)개. 프레임마다
  쓰기 한 번이면 세션 1000개에서 `send()`가 서버 CPU의 48%였다. 전송 중인 버퍼는 한도에 세지 않는다.
- `on_write()`는 오류면 닫고, 아니면 그 사이에 쌓인 것을 바로 쓴다.
- 예외는 `no_buffer_space`(`ENOBUFS`, 부하 중인 macOS loopback에서 보였다): 커널 메모리가 모자란 것이고, asio에는
  기다릴 준비 완료 이벤트가 없다. `retry_write()`는 이미 보낸 바이트를 뷰에서 빼고 나머지를 `WRITE_RETRY_DELAY`(10 ms)
  뒤에 쓴다. 첫 실패부터 `WRITE_RETRY_LIMIT`(1 s)가 지나도 실패하면 닫는다. 그동안 `send()`는 큐에 넣기만 하므로
  한도는 그대로다.
- 쓰기는 `bind_immediate_executor(executor())`를 쓴다. 호출 안에서 끝난 쓰기는 post하지 않고 그 자리에서
  완료된다. 재귀는 4096 / 64번 쓰기 안에 끝난다.
- 그 밖에는 `send()` 안에서 쓰지 않는다. 시도해 보니 보낸 스레드가 모든 수신자에게 직접, 쓰기 한 번에 프레임
  하나씩 썼고 처리량이 절반이 됐다.
- **전송 중인 바이트는 `batch_`가 소유한다.** `close()`가 전송 중에 큐를 비울 수 있어서다.
- await 뒤에 pop하던 송신 코루틴은 빈 deque를 건드려 다섯 번에 한 번꼴로 크래시했다.
  회귀 테스트는 `smoke_test`의 `test_close_during_write`.
- co_await나 비동기 완료를 사이에 두고 컨테이너 상태를 가정하지 않는다.
- `shard::room_broadcast_local()`은 방 목록을 도는 동안 멤버를 닫을 수 있다(큐 넘침). 그래서 `shard::remove()`와
  `shard::room_local_remove()`는 루프가 끝날 때까지 지우기를 미룬다.

`close()`는 멱등이다: 워치독 타이머와 재시도 타이머를 취소하고, 소켓을 닫고, 큐와 터널 표를 비우고, 방에서 나가고,
샤드의 map에서 세션을 뺀다.
map, 돌고 있던 코루틴, 진행 중인 쓰기가 참조를 놓으면 객체가 해제된다.

### 서버 시작/정지 (`ServerLib/server.cpp`)

- `server(server_options)`. 옵션: `ip`, `port`, `threads`, `sid`, `session_timeout`, `backlog`, `max_sessions`,
  `max_room_members`.
- 생성자가 LOBBY 핸들러를 등록한다. msgid 충돌은 예외를 던진다.
- `init_instance()`: open/bind/listen. 포트를 잡고 OS가 연결을 줄 세운다. accept는 하지 않는다.
  큐 길이는 `listen_config.backlog`이다. 큐보다 큰 연결 폭주는 reset된다.
  backlog가 OS 한도보다 크면 소켓을 열기 전에 시작을 거부한다
  (`os_limits::listen_backlog_limit()`: Linux `net.core.somaxconn`, macOS `kern.ipc.somaxconn`, 기본 128).
  한도를 모르는 환경(Windows)에서는 검사하지 않는다. 그래서 기본 설정의 macOS에서는 `backlog`를 낮추거나
  `sudo sysctl -w kern.ipc.somaxconn=<n>`이 필요하다.
  `max_sessions`에 여유 64를 더한 수가 열린 파일 수 한도(`os_limits::open_files_limit()`, `ulimit -n`.
  Windows에서는 검사하지 않는다)를 넘어도 거부한다. 기본 설정의 macOS 셸은 256이므로 먼저
  `ulimit -n 1064` 이상을 실행하거나 `max_sessions`를 낮춘다. `max_sessions`를 넘는 연결은 accept 직후
  닫는다. 로그에는 첫 번째와 이후 1000번째마다 남는다.
- `start()`: 시그널 핸들러, accept 코루틴, 워커 스레드를 띄우고 바로 반환한다.
  `init_instance()` 없이 부르면 `std::logic_error`를 던진다.
- `stop()`: "acceptor 닫기 + 재시도 타이머 취소 + 모든 세션 닫기 + work guard 놓기"를 샤드 0에 post한다.
  막지 않는다.
- accept 루프와 시그널 핸들러도 샤드 0에서 돌므로 `stop()`과 동시에 실행되지 않는다.
  accept가 실패하면 로그를 남기고 100 ms 뒤에 다시 시도한다. 디스크립터 소진 같은 실패는 무언가 풀릴 때까지
  계속되기 때문이다.
- 각 샤드의 `io_context`는 `start()`부터 `stop()`까지 work guard를 쥔다. 그래서 세션이 없는 샤드도 계속 돈다.
- `wait()`: join.
- `exit_instance()`: listen 소켓을 닫는다. `wait()` 뒤에, 또는 `start()`를 부른 적이 없을 때.
- SIGINT/SIGTERM은 `signal_set`으로 들어와 `stop()`을 부른다.
- 포트 0은 임시 포트를 고른다. `port()`로 읽는다(테스트용).
- `init_instance()`는 TIME_WAIT 연결이 재시작을 막지 않도록 `reuse_address(true)`를 켠다.
  - Linux와 macOS: 다른 서버가 listen 중인 포트는 여전히 bind에 실패하므로 listen 단계가 종료 코드 2로
    실패한다.
  - Windows: `SO_REUSEADDR` 때문에 bind가 성공하므로 같은 포트의 두 번째 서버가 오류 없이 시작한다
    (2026-12-09 확인). 알려진 제약이다.
- 서버 하나가 게이트웨이와 LOBBY 백엔드를 겸한다. 게이트웨이를 별도 프로세스로 나누고 서버 간 구간을 설계하는 것은
  나중이다(이슈 #13). 지역별 게이트웨이는 이슈 #19. sid의 `idc` 부분은 그것을 위해 남겨 두었다.

### 생명주기 메서드 이름

생명주기를 가진 모든 객체는 이 이름을 항상 짝으로 쓴다:

| 메서드 | 뜻 | 되돌리는 것 |
|---|---|---|
| `pre_init_instance` | 다른 모든 것보다 먼저 필요한 것: 설정을 받아 검증, 로거 시작, 의존성 확인 | `exit_instance` |
| `init_instance` | 자원 확보: DB 연결, 에셋, 핸들러 등록, 소켓 bind/listen(아직 accept는 안 함) | `exit_instance` |
| `start` | 동작 시작: 스레드, accept, 타이머, 다른 서버로의 연결 | `stop` |

- `exit_instance`는 `init_instance`와 `pre_init_instance`가 확보한 것을 역순으로 해제한다. `stop`은 `start`가
  시작한 것을 끝낸다(join 포함). 해체는 구성의 역순이다.
- 연결 객체(`session`, 클라이언트 세션)는 `start`/`close`를 쓴다. 소켓을 닫는 것이 이 영역의 용어이고, 세션이
  시작한 모든 것을 끝낸다.
- 종료 코드는 작은 양수이며 실패할 수 있는 생명주기 메서드마다 하나다(1 config/logger, 2 init, 3 start).

### 클라이언트

- 둘 다 단일 스레드 `io_context`에서 코루틴 셋을 돌린다: 수신 루프, 하트비트, (DummyClient는) 채팅 타이머.
- 송신은 동기 `write_frame`이다.
- 받은 DATA는 클라이언트 자신의 `message_dispatcher`를 거쳐 멤버 함수 핸들러로 간다.
- `NetworkClient`는 메인 스레드에서 stdin을 읽고 `asio::post`로 io 스레드에 줄을 넘긴다.

## 테스트

CTest에 아홉이 등록되어 있다.

- `wire_test`, `smoke_test`, `app_test`, `dummy_client_test`, `chat_test`, `load_test`,
  `contract_single_test`, `contract_gateway_test` - 실행 파일. "프로젝트" 참고.
- `check_vs_sync` - vcxproj와 CMake의 소스 목록이 같은지 확인하는 CMake 스크립트(`tests/check_vs_sync.cmake`).
  VS 솔루션에는 보이지 않는다.

```
ctest --preset windows-msvc                                   # all
ctest --preset windows-msvc -R smoke_test --output-on-failure  # one
.\build\vs\Debug\bin\smoke_test.exe                            # run the VS build directly
```

- 모든 테스트는 `main()` 첫 줄에서 `test_support::init()`(`tests/test_support.h`)을, wirecore 위의 테스트는
  `wirecore::testing::init()`을 부른다. 새 테스트 실행 파일도 같이 해야 한다.
  - 출력 버퍼링을 끈다.
  - Windows에서 CRT 단언, `abort`, 접근 위반이 **대화상자 없이** stderr로 간다.
- 간헐적 실패는 실행 파일을 수십 번 돌리며 실패 횟수를 세어 조사한다
  (`$LASTEXITCODE`를 모으는 PowerShell `for` 루프).

### 대화형 경로

자동 테스트가 덮지 않는다. 테스트의 stdin이 콘솔이 아니기 때문이다.

- Windows 콘솔에 한국어 입력(`console::read_line`): 사용자가 확인(2026-09-19).
- Windows 서버에서 ESC(`console::key_watcher`): 사용자가 확인(2026-09-19).
  ESC → 세션 종료 → `server stopped` → 종료 코드 0.
- `common/console.h`의 POSIX 경로(termios, poll 기반 ESC 감시)를 Linux(WSL2)와 macOS에서 2026-12-25에 가상
  터미널로 확인했다:
  - ESC 하나면 서버가 종료 코드 0으로 멈추고 `ESC pressed: stopping`을 남긴다.
  - 화살표 키(`ESC [ A`), F1(`ESC O P`), 문자로는 멈추지 않는다.
  - 종료 뒤 터미널에 `icanon`과 `echo`가 돌아온다.
  - stdin이 파이프이면 감시가 꺼지고(안내 없음), SIGTERM으로는 코드 0으로 끝난다.
  실제 키 입력으로는 써 보지 않았다. 자동 실행은 stdin이 콘솔이 아니라서 비활성 상태로 남는다.

## 변경 절차

**메시지 추가.** msgid는 자동이다.

1. `ProtoLib/chat.proto`에 정의한다.
2. `ServerLib/lobby_service.cpp`에 `void on_xxx(session&, const chat::xxx&)`를 쓰고 `register_lobby_handlers`에
   `regist` 한 줄을 추가한다.
3. 클라이언트에서는 생성자에 `lobby_.regist(&client_session::on_xxx)`.
4. `docs/protocol.ko.md` 8절을 갱신한다(msgid 값 포함).

**와이어 변경**(`docs/protocol.ko.md` 15.3절). 모든 클라이언트가 함께 바뀌어야 한다.

1. `wire.h`/`frame.h`를 고친다.
2. `wire_test`가 실패하는 것을 확인한 뒤 기대 바이트를 고친다.
3. `docs/protocol.ko.md`의 표와 11절 예시, 이 문서의 와이어 프로토콜 절을 고친다.
   `wire_test`의 `test_documented_examples`가 예시를 구현과 대조한다.

**시작 단계 변경.** `ServerLib/server_app.cpp`의 `PHASES[]`에 행 하나, 멤버 함수 둘, 같은 위치의 `phase_id` 값
하나를 추가한다. `static_assert`가 표와 enum의 크기를 같게 지킨다. 이 문서의 단계 표, `docs/startup.md`의
다이어그램, `tests/app_test.cpp`의 기대 trace를 갱신한다.

소스 파일 추가, `.proto` 추가, 변경 검증: `docs/build.ko.md`의 "변경 절차".
