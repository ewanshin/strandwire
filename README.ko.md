strandwire
====

[English](README.md) | 한국어

[![CI](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml/badge.svg)](https://github.com/ewanshin/strandwire/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

standalone asio와 C++20 코루틴으로 만든 멀티스레드 TCP 채팅 서버와 클라이언트 두 종.
Windows, Linux, macOS에서 동작한다.

- 기술 스택: standalone asio 1.38.2, C++20 코루틴, protobuf 3.21.12, spdlog 1.17.0, CMake 3.21+
- 검증 환경: Windows(MSVC), Linux(g++ 11), macOS(Apple clang 21)
- 프로토콜: 길이 접두 프레이밍(LPN) + protobuf 본문

설계 하이라이트
---

**동시성**

- 워커 스레드마다 샤드 하나: 자기 `io_context`와 자기 세션들. 세션 코드에는 strand도 락도 필요 없다.
- 최대 300명의 채팅방과 지금 있는 방 목록. 방마다 샤드 하나가 맡아 입장, 퇴장, 채팅 줄의 순서를 정한다.
- 방의 채팅 한 줄은 멤버가 있는 샤드마다 post 하나다. 각 샤드가 자기 멤버들의 큐에 넣고 flush 한 번에 쓴다.
  메시지는 한 번만 인코드하고, 모든 수신자가 그 버퍼를 공유한다.
- 송신 큐가 1 MiB(또는 4096프레임)를 넘게 되는 세션은 끊는다. 느린 수신자 때문에 서버 메모리가 한없이 늘지 않는다.
- 송신 중에 세션을 닫으면 다섯 번에 한 번꼴로 크래시했다. 수정한 뒤 이 경쟁 조건을 100번 일으키는
  회귀 테스트를 두었다(`test_close_during_write`).

**프로토콜**

- 빅 엔디언을 바이트 단위로 조립한다. 구조체 memcpy를 쓰지 않는다.
- 터널: TCP 연결 하나 위에 서버 종류별 논리 채널을 둔다.
- msgid는 protobuf 메시지 이름의 FNV-1a 해시다. 손으로 관리하는 id 표가 없다.
- `wire_test`가 `docs/protocol.md`의 바이트 예시를 실제 구현과 대조한다.
- 문자열은 올바른 UTF-8이어야 한다. 서버는 그 밖의 것을 거부한다.

**운영과 빌드**

- 시작 과정을 단계로 나눈다. 실패하면 올라온 단계만 해체하고 단계별 종료 코드를 돌려준다.
  모든 단계가 올라오기 전에는 아무것도 accept하지 않는다.
- CI가 Windows, Linux, macOS에서 빌드하고 테스트한다.
- CMake 빌드와 직접 관리하는 Visual Studio 솔루션이 어긋나지 않는지 테스트로 확인한다(`check_vs_sync`).

성능
---

세션 1000개가 모두 한 방에 있다. 서버는 채팅 한 줄을 1000명 모두에게 보내므로, 요청 부하는 주기마다
메시지 1000²개다. Linux, Release 빌드, 서버 스레드 4개:

| 요청 msg/s | 클라이언트 프로세스 | 전달 msg/s | 지연 p50 | 지연 p99 | 연결이 남은 세션 |
|---|---|---|---|---|---|
| 500k | 8 | 482,490 | 0.6 ms | 2.3 ms | 1000 |
| 1M | 8 | 963,501 | 1.1 ms | 3.9 ms | 1000 |
| 2M | 8 | 1,925,410 | 2.5 ms | 6.2 ms | 1000 |
| 4M | 8 | 3,844,910 | 5.7 ms | 30.8 ms | 1000 |
| 6M | 16 | 5,553,250 | 5.5 ms | 18.3 ms | 1000 |
| 8M | 16 | 5,552,030 | 422.6 ms | 1,671.2 ms | 613 |

![세션 1000개에서 요청 부하 대비 전달량](docs/benchmark-1000-sessions.svg)

- 방이 생기기 전에 전체 채팅 하나로 쟀다. 지금은 1000명 방 하나가 같은 수치를 내고, 약 100명 방 10개는 1M을
  p50 1.2 ms로 처리한다([채팅방](docs/benchmark.ko.md#결과-linux-채팅방)).
- 6M까지 서버는 모든 세션을 유지한다. 8M에서는 송신 큐가 넘쳐 세션을 끊는다.
- 4M 위에서는 클라이언트 프로세스 8개의 CPU가 모자라서 부하를 16개에 나눴다.
- 한 대의 PC에서 루프백으로 측정했다: Intel i9-13900HX 노트북, WSL2의 Ubuntu 22.04.
- 서버 CPU의 77%가 커널의 `writev` 안에 있다(1M에서 perf 프로파일).
- macOS에서는 500k에서 모든 세션을 유지한다. 그 위에서는 스레드가 2개 이상이면 루프백에서 세션 대부분을 잃는다.
  한계는 CPU나 서버 코드가 아니라 macOS 커널에 있다.
- 스레드 1개로 4M까지 모든 세션을 유지한다. Rust tokio는 1M까지 유지하고 Go는 500k에서 일부를 잃는다.
  스레드 4개에서는 Rust와 Go도 4M까지 모든 세션을 유지한다. 루프백은 스레드 1개에서의 차이를 키운다: 서버가
  클라이언트를 깨우는 비용까지 내고, 시간에 흩어진 Rust의 쓰기는 클라이언트를 훨씬 자주 깨운다
  ([비교](docs/benchmark.ko.md#다른-구현과의-비교)).

측정 방법, 전체 스레드 수별 결과, macOS 결과: [`docs/benchmark.ko.md`](docs/benchmark.ko.md).

구성
---

| 이름 | 내용 |
|---|---|
| `LogLib` | spdlog 비동기 로거를 감싼 로거 |
| `ProtoLib` | `.proto`와 생성 코드 |
| `ServerLib` | 서버 로직 (asio, 스레드마다 `io_context` 하나) |
| `NetworkServer` | 서버 실행 파일 |
| `NetworkClient` | 대화형 콘솔 클라이언트 |
| `DummyClient` | 부하 클라이언트 |
| `common/lpn` | 와이어 프로토콜 구현 (헤더 전용) |
| `tests` | `wire_test`(바이트 단위), `smoke_test`(인프로세스 종단 간), `app_test`(설정과 시작 단계) |

빌드
---

```
git submodule update --init --recursive
cmake --preset windows-msvc    # linux / macos
cmake --build --preset windows-msvc
ctest --preset windows-msvc
```

- Windows의 Ninja 프리셋은 VS 개발자 명령 프롬프트에서 실행한다.
- 첫 빌드는 protobuf를 소스에서 컴파일하므로 몇 분이 더 걸린다.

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

```
NetworkServer --sid 0.0.11.1 --config lobby_config.json   # ESC 또는 Ctrl+C로 종료
NetworkClient 127.0.0.1 10000 <name>
DummyClient --ip 127.0.0.1 --port 10000 --session 100 --duration 10
```

서버의 명령줄은 인스턴스의 정체(`--ip`, `--sid`)와 환경 파일(`--config`)만 지정한다. 포트, 스레드, 타임아웃, 방 크기,
로그 설정은 파일에 둔다. `NetworkServer/lobby_config.example.json` 참고. 파일이 없으면 10000번 포트로 뜬다. 클라이언트는
`--log-level <level>`과 `--log-dir <폴더>`(기본은 파일 로그 없음)를 받는다.

상태와 한계
---

개인 프로젝트다. 운영 환경에 쓸 수 있는 상태가 아니다.

- 인증과 암호화가 없다. 로그인은 이름만 정한다.
- 프로세스 하나가 gateway와 lobby를 겸한다.
- 방은 멤버 집합일 뿐이다: 멤버 목록, 방장, 비밀번호, 기록이 없다. 세션은 한 번에 방 하나에 있다.
- Windows에서는 같은 포트에 두 번째 서버가 오류 없이 뜬다.
계획: Godot 클라이언트, gateway 프로세스 분리.

문서
---

| 문서 | 내용 |
|---|---|
| `docs/architecture.ko.md` | 프로젝트 구성, 와이어 프로토콜 요약, 스레드 모델, 세션과 서버 생명주기, 테스트 |
| `docs/build.ko.md` | OS별 빌드(CMake, Visual Studio 솔루션, protobuf)와 실행 파일 사용법 |
| `docs/startup.ko.md` | 서버 시작, 실패, 정지를 시퀀스 다이어그램으로. 실제 시작 로그 포함 |
| `docs/protocol.ko.md` | 프로토콜: 바이트 배치, 메시지, 예시, 설계 결정, 변경 가이드 |
| `docs/benchmark.ko.md` | 부하 측정, 실행 방법, 측정이 보여 주는 것과 보여 주지 못하는 것 |
| `docs/specs/2026-09-17-asio-cmake-migration-design.ko.md` | asio/CMake 이식 설계와 검토한 대안 |

모든 문서는 영어판(`*.md`)과 한국어판(`*.ko.md`)이 있다. 코드 주석은 영어 뒤에 한국어가 따른다.

의존성
---

| 라이브러리 | 버전 | 라이선스 | 방식 |
|---|---|---|---|
| asio (standalone) | 1.38.2 | BSL-1.0 | git submodule, 헤더 전용 |
| protobuf | 3.21.12 | BSD-3-Clause | git submodule, 소스 빌드 |
| spdlog | 1.17.0 | MIT | git submodule, 헤더 전용 |

출처와 라이선스
---

- 2020년: zeliard/EasyGameServer(MIT)를 축소해 다시 썼다. WinSock2 overlapped I/O와 APC를 썼다.
- 2026년: 서버를 asio와 CMake로 처음부터 다시 썼다. 부하 테스트 클라이언트의 동작은 2020년 판을
  이어받았다.

MIT License. `LICENSE` 참고. EasyGameServer 고지는 `NOTICE`에 있다.
