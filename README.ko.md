strandwire
====

[English](README.md) | 한국어

[![CI](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml/badge.svg)](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

서버 프로세스 둘로 된 TCP 채팅 서비스와 클라이언트 두 종. standalone asio와 C++20 코루틴으로 만들었다.
Windows, Linux, macOS에서 동작한다.

```
clients -- TCP, length-prefixed protobuf --> GatewayServer -- ZeroMQ --> ChatServer
                                             connections,                login, rooms,
                                             framing, limits             chat
```

- `ChatServer`와 클라이언트는 이 저장소에 있다.
- `GatewayServer`와 서버 틀은 [wirecore](https://github.com/ewanshin/wirecore)에 있다. 애플리케이션과 무관한 서버
  코드를 모은 내 라이브러리다. 여기서는 git 서브모듈(`third_party/wirecore`)이고, strandwire를 빌드하면 두 서버가 모두
  빌드된다.
- 기술 스택: standalone asio 1.38.2, C++20 코루틴, ZeroMQ(libzmq 4.3.5), protobuf 3.21.12, spdlog 1.17.0, CMake 3.21+
- 검증 환경: Windows(MSVC), Linux(g++ 11), macOS(Apple clang 21)

설계 하이라이트
---

**채팅 서비스(`ChatLib`, 이 저장소)**

- 스레드마다 샤드 하나: 자기 `io_context`와 자기 세션들. 세션과 방 코드에는 mutex가 필요 없다.
- 방마다 샤드 하나가 맡아 입장, 퇴장, 채팅 줄의 순서를 정한다. 모든 멤버가 같은 순서로 본다.
- 방의 채팅 한 줄은 인원과 관계없이, 멤버가 있는 샤드와 gateway마다 레코드 하나다.
- 터널이 닫혀도 로그인이 30초 남는다. 그래서 같은 연결에서 다시 로그인하지 않고 터널을 다시 열 수 있다.
- 샤드를 건너는 메시지는 ticket을 싣는다. 그동안 버려진 입장에 대한 답은 버린다.

**Gateway와 link(wirecore)**

- gateway는 클라이언트 메시지를 파싱하지 않고 넘긴다. 새 채팅 메시지가 생겨도 고칠 것이 없다.
- 터널: TCP 연결 하나 위에 서버 종류별 논리 채널을 둔다. 살아 있는 뒷단은 gateway가 고른다.
- 뒷단으로 가는 레코드는 묶어서 보내고, 클라이언트로 가는 프레임은 `writev` 하나에 64개까지 담는다. 한 gateway 샤드에서
  한 줄을 받는 이들은 인코딩된 버퍼 하나를 함께 쓴다.
- 송신 큐가 1 MiB(또는 4096프레임)를 넘게 되는 클라이언트는 끊는다. 느린 수신자 때문에 서버 메모리가 한없이 늘지
  않는다.
- `ChatServer`가 멈춰도 gateway는 클라이언트의 연결을 유지하고, 다시 뜨면 클라이언트가 다시 로그인할 수 있다.

**테스트와 빌드**

- `load_test`는 실제 gateway와 채팅 서비스를 한 프로세스에서 돌린다: 읽기를 멈춘 클라이언트, 40개의 동시 채팅, 쓰는
  중에 닫기 100번, 임의 프레임.
- `contract_gateway_test`는 `docs/protocol.md`의 답을 클라이언트에서만 보고 확인하고, `wire_test`는 그 바이트 예시를
  확인한다.
- 시작 과정을 단계로 나누고 단계마다 종료 코드를 둔다. 모든 단계가 올라오기 전에는 아무것도 accept하지 않는다.
- CI가 Windows, Linux, macOS에서 빌드하고 테스트한다.
- CMake 빌드와 직접 관리하는 Visual Studio 솔루션이 어긋나지 않는지 테스트로 확인한다(`check_vs_sync`).

성능
---

세션 1000개가 모두 한 방에 있다. 채팅 한 줄은 1000명 모두에게 가므로, 요청 부하는 주기마다 메시지 1000²개다.
Linux, Release 빌드, 샤드 스레드는 5개다: `GatewayServer` 4개와 `ChatServer` 1개. 프로세스마다 link 스레드와 ZeroMQ I/O
스레드가 하나씩 더 있다.

| 요청 msg/s | 클라이언트 프로세스 | 전달 msg/s | 지연 p50 | 지연 p99 | 연결이 남은 세션 |
|---|---|---|---|---|---|
| 500k | 8 | 463,188 | 0.5 ms | 3.2 ms | 1000 |
| 1M | 8 | 948,281 | 1.2 ms | 6.3 ms | 1000 |
| 2M | 8 | 1,912,900 | 1.6 ms | 5.0 ms | 1000 |
| 4M | 8 | 3,839,640 | 6.0 ms | 130 ms | 1000 |
| 6M | 20 | 5,466,309 | 4.5 ms | 21.6 ms | 1000 |
| 8M | 20 | 7,177,880 | 82 ms | 1,077 ms | 1000. 3번 중 한 번은 431 |

![세션 1000개에서 요청 부하 대비 전달량](docs/benchmark-1000-sessions.svg)

- 3번 잰 값의 중앙값이다. 한 대의 PC에서 루프백으로 측정했다: Intel i9-13900HX 노트북, WSL2의 Ubuntu 22.04.
- 6M까지 서버는 모든 세션을 유지한다. 전달량이 요청보다 적은 것은 연결하고 로그인하는 시간도 넣어 계산하기 때문이다.
- 같은 부하에서 `v1.1.0`의 단일 서버(`NetworkServer`, 스레드 4개)도 6M까지 중앙값이 같다. 4M에서는 쌍의 3번 중 한 번이
  2.6 % 적게 전달했다.
- 쌍은 500k와 4M 이상에서 단일 서버의 1.2배 CPU를 쓰고, 1M과 2M에서는 거의 같다.
- 2M과 4M에서는 지연이 실행마다 다르다. 두 부하 모두 3번 중 한 번은 p99가 1.1초였다. 단일 서버는 그렇지 않았다.
- 8M에서는 두 서버 모두 3번 중 한 번 세션을 잃었다.
- `v1.1.0`은 Rust, Go, asio 예제 방식, Node.js로 쓴 서버와도 비교했다
  ([비교](docs/benchmark.ko.md#다른-구현과의-비교)).

범위, CPU, 측정 방법, 이전 결과: [`docs/benchmark.ko.md`](docs/benchmark.ko.md).

구성
---

| 이름 | 설명 |
|---|---|
| `ProtoLib` | `.proto` 파일과 생성 코드 |
| `ChatLib` | 채팅 서비스: 로그인, 방, 채팅 |
| `ChatServer` | 그 서버 실행 파일 |
| `NetworkClient` | 대화형 콘솔 클라이언트 |
| `DummyClient` | 부하 클라이언트 |
| `GatewayServer` | 클라이언트를 받는 서버 실행 파일. wirecore의 것 |
| `tests` | `wire_test`, `dummy_client_test`, `chat_test`, `load_test`, `contract_gateway_test` |
| `bench` | 비교용으로 asio, Go, Rust, Node.js로 만든 같은 채팅 서버 |

이전 버전의 프로세스 하나짜리 서버 `NetworkServer`는 태그 `v1.1.0`에 있다.

빌드
---

```
git submodule update --init --recursive
cmake --preset windows-msvc    # linux / macos
cmake --build --preset windows-msvc
ctest --preset windows-msvc
```

- Windows의 Ninja 프리셋은 VS 개발자 명령 프롬프트에서 실행한다.
- 첫 빌드는 protobuf와 libzmq를 소스에서 컴파일하므로 몇 분이 더 걸린다.

Visual Studio (Windows)
---

1. 새 PC에서는 protobuf와 libzmq를 먼저 한 번 빌드한다.
   ```
   powershell -ExecutionPolicy Bypass -File third_party\wirecore\tools\build_protobuf.ps1
   powershell -ExecutionPolicy Bypass -File third_party\wirecore\tools\build_zmq.ps1
   ```
2. `strandwire.sln`을 VS 2022 이상에서 연다.

- 구성: `Debug|x64`, `Release|x64`. 출력: `build\vs\<Configuration>\bin\`.
- 공통 설정: `strandwire.config.props`, `strandwire.props`.
- CMake가 생성한 것이 아니라 직접 관리하는 솔루션이다. 소스 파일을 추가하거나 지우면 vcxproj와
  `CMakeLists.txt`를 함께 고친다. 어긋나면 CTest `check_vs_sync`가 실패한다.

실행
---

저장소 루트에서, 서버는 각각 자기 터미널에서:

```
ChatServer    --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer/chat_config.example.json
GatewayServer --ip 127.0.0.1 --sid 0.0.2.1  --config ChatServer/gateway_config.example.json
NetworkClient 127.0.0.1 10000 <name>
DummyClient --ip 127.0.0.1 --port 10000 --session 100 --duration 10
```

실행 파일은 `build/<preset>/bin/`에 있다. 서버는 Ctrl+C로 멈춘다. `NetworkClient`에서는 `/join <방>`으로 방에 들어가고,
입력 한 줄이 채팅 메시지이며, `quit`으로 끝낸다.

서버의 명령줄은 인스턴스의 정체(`--ip`, `--sid`)와 환경 파일(`--config`)만 지정한다. 나머지는 파일에 둔다. 클라이언트는
`--log-level <level>`과 `--log-dir <폴더>`(기본은 파일 로그 없음)를 받는다.

상태와 한계
---

개인 프로젝트다. 운영 환경에 쓸 수 있는 상태가 아니다.

- 인증과 암호화가 없다. 로그인은 이름만 정한다.
- 두 서버 사이의 link에도 암호화와 인증이 없다. `ChatServer`는 사설 주소에 둔다.
- 모든 방은 `ChatServer` 하나에 있다. gateway는 뒷단을 여럿 쓸 수 있지만 방을 나누어 갖지는 않는다.
- 방은 멤버 집합일 뿐이다: 멤버 목록, 방장, 비밀번호, 기록이 없다. 세션은 한 번에 방 하나에 있다.

계획: Godot 클라이언트.

문서
---

| 문서 | 내용 |
|---|---|
| `docs/architecture.ko.md` | 두 프로세스, 프로젝트, 세션, 방과 순서, 클라이언트, 테스트 |
| `docs/build.ko.md` | OS별 빌드(CMake, Visual Studio 솔루션, protobuf)와 실행 파일 사용법 |
| `docs/startup.ko.md` | 두 서버의 시작, 실패, 정지를 시퀀스 다이어그램으로. 실제 로그 포함 |
| `docs/protocol.ko.md` | 채팅 메시지, 답, 오류 코드, 흐름, 바이트 예시 |
| `docs/benchmark.ko.md` | 부하 측정, 실행 방법, 측정이 보여 주는 것과 보여 주지 못하는 것 |
| `docs/specs/2026-09-17-asio-cmake-migration-design.ko.md` | asio/CMake 이식 설계와 검토한 대안 |
| [wirecore의 문서](https://github.com/ewanshin/wirecore/tree/master/docs) | 프레임 형식, gateway, link, 뒷단의 틀 |

모든 문서는 영어판(`*.md`)과 한국어판(`*.ko.md`)이 있다. 코드 주석은 영어 뒤에 한국어가 따른다.

의존성
---

| 라이브러리 | 버전 | 라이선스 | 방식 |
|---|---|---|---|
| wirecore | 서브모듈 커밋 | MIT | git submodule. 아래 라이브러리는 그 서브모듈이다 |
| asio (standalone) | 1.38.2 | BSL-1.0 | git submodule, 헤더 전용 |
| protobuf | 3.21.12 | BSD-3-Clause | git submodule, 소스 빌드 |
| spdlog | 1.17.0 | MIT | git submodule, 헤더 전용 |
| libzmq | 4.3.5 | MPL-2.0 | git submodule, 소스 빌드 |

출처와 라이선스
---

- 2020년: zeliard/EasyGameServer(MIT)를 축소해 다시 썼다. WinSock2 overlapped I/O와 APC를 썼다.
- 2026년: 서버를 asio와 CMake로 처음부터 다시 썼다. 부하 테스트 클라이언트의 동작은 2020년 판을
  이어받았다.

MIT License. `LICENSE` 참고. EasyGameServer 고지는 `NOTICE`에 있다.
