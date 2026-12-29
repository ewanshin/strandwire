# 빌드와 실행

[English](build.md) | 한국어

OS별로 CMake 또는 Visual Studio 솔루션으로 빌드하는 법과 서버, 클라이언트, 테스트를 실행하는 법.
타깃이 무엇인지는 `docs/architecture.ko.md`에 있다.

**두 빌드 체계를 모두 유지한다.** CMake 프리셋과 손으로 관리하는 Visual Studio 솔루션이다. 빌드에 영향을 주는
변경은 둘 다에 넣고 둘 다 검증한다.

## 빌드

strandwire의 서브모듈은 `third_party/wirecore` 하나다. third-party 라이브러리는 wirecore의 서브모듈이므로 `--recursive`로
받는다.

요구 사항: CMake 3.21+, Ninja, C++20 컴파일러(MSVC 2022+, GCC 11+, Clang 14+).

CMake 최소 버전은 3.21로 고정한다. Ubuntu 22.04 LTS에 기본으로 들어 있는 CMake(3.22)로 빌드되게 하기 위해서다.
3.25 이후 기능(`add_subdirectory(... SYSTEM)`, 프리셋 스키마 4+)은 쓰지 않는다.

```
git submodule update --init --recursive
cmake --preset windows-msvc        # or linux / macos
cmake --build --preset windows-msvc
ctest --preset windows-msvc
```

- 출력: `build/<preset>/bin/`.
- 이 프리셋들은 Debug로 빌드한다. 각각 이름 뒤에 `-release`를 붙인 Release 짝이 있다: `windows-msvc-release`,
  `linux-release`, `macos-release`. 성능은 이것으로 잰다.
- 테스트 하나만: `ctest --preset windows-msvc -R chat_test --output-on-failure`.
- 첫 빌드는 protobuf, protoc, libzmq를 소스에서 컴파일한다. 몇 분이 더 걸린다.
- CMake 빌드는 wirecore의 `EchoServer`와 `GatewayServer`도 빌드한다.
- CMake 4에서 나오는 protobuf의 `cmake_minimum_required` deprecation 경고는 무해하다.

### Windows (CMake)

Ninja 프리셋은 VS 개발자 환경이 필요하다. 일반 PowerShell에서:

```
cmd /c "call ""C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"" >nul 2>&1 && cmake --preset windows-msvc && cmake --build --preset windows-msvc && ctest --preset windows-msvc"
```

- VS 2022만 있는 PC: `...\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat`.
- git bash의 `cmd //c`로 부르면 조용히 실패한다. PowerShell을 쓴다.

### Linux (WSL2에서 검증)

WSL2 Ubuntu 22.04 (g++ 11.4, CMake 3.22, Ninja 1.10). `linux` 프리셋은 빌드되고 CTest 테스트가 모두 통과한다.
경고는 모두 protobuf에서 난다: `linux`에서는 그 소스의 두 개, `linux-release`에서는 그것을 컴파일할 때 GCC 11이 잘못
내는 두 개(`-Wstringop-overflow`, `-Wstringop-overread`). strandwire의 파일은 경고를 내지 않는다.

```
rsync -a --delete --exclude .git --exclude .vs --exclude build \
      --exclude third_party/_install --exclude third_party/_build /mnt/<drive>/<repo>/ ~/strandwire/
cd ~/strandwire && cmake --preset linux && cmake --build --preset linux && ctest --preset linux
```

- `/mnt/<drive>`(Windows 파일 시스템)에서 직접 빌드하면 매우 느리다. 먼저 WSL 홈으로 복사한다.
- `.vs`는 Visual Studio가 잠그고 있다. 복사에서 제외한다.
- 셸 스크립트와 Go 소스는 모든 OS에서 LF로 체크아웃된다(`.gitattributes`). 그래서 복사본을 그대로 실행할 수 있다.
- PowerShell에서 WSL을 부르면 `$` 변수와 따옴표가 깨진다. 스크립트를 파일에 두고
  `wsl.exe -d Ubuntu -- bash /mnt/c/.../script.sh`로 실행한다.
- `sudo`는 비밀번호가 필요해 자동화할 수 없다. 패키지는 사용자가 직접 설치한다.
- WSL2 안의 서버는 Windows에서 `127.0.0.1:<port>`로 접속된다. 교차 접속 확인에 쓴다.

### macOS (SSH로 검증)

LAN의 Mac에 있는 클론(`<user>@<mac-host>`, 키 인증). `macos` 프리셋으로 빌드하고 CTest 테스트를 거기서 돌린다.
macOS에서는 SSH 셸의 `ulimit -n` 256에서 CTest 테스트가 모두 통과한다.

```
tr -d '\r' < script.sh | ssh -o BatchMode=yes <user>@<mac-host> 'bash -s'
# inside script.sh:
cd <repo>
export PATH="/opt/homebrew/bin:$PATH"
git fetch origin && git reset --hard origin/<branch>
git submodule update --init --recursive --depth 1
cmake --preset macos && cmake --build --preset macos && ctest --preset macos
```

- Mac의 저장소는 GitHub 클론이다. **검증할 커밋을 먼저 origin에 push해야 한다.**
  스크립트가 클론을 그 커밋으로 맞춘다. `build/`는 gitignore되어 있으니 끝난 뒤에는 로그만 지운다.
- Mac은 꺼져 있거나 잠들어 있을 수 있다. SSH가 시간 초과되면 macOS 검사를 보류로 기록한다.
- 오래 걸리는 실행(벤치마크)은 `nohup caffeinate -i <command> > /tmp/<log> 2>&1 < /dev/null &`로 시작하고 로그를
  확인한다. Mac이 잠들지 않고, SSH 연결이 끊겨도 실행이 계속된다.
- 비대화형 SSH 셸에는 Homebrew가 PATH에 없다. 스크립트에서 `/opt/homebrew/bin`을 앞에 붙인다.
- 스크립트는 표준 입력으로 파일째 보낸다. Windows에서 만든 파일은 CR을 제거한다.
- Mac의 방화벽이 꺼져 있어서 listen하는 서버가 권한 대화상자를 띄우지 않는다.
  켜져 있다면 서버나 테스트를 돌리기 전에 사용자에게 알린다.
- 교차 접속: Windows에서 `DummyClient --ip <mac-host>`.

### Visual Studio 솔루션 (Windows, 손으로 관리)

일상적인 Windows 개발은 루트의 `strandwire.sln`으로 한다. CMake가 생성하지 않고 손으로 관리한다.

- strandwire 프로젝트 10개: `ProtoLib`, `ChatLib`, `ChatServer`, `NetworkClient`, `DummyClient`, `wire_test`,
  `dummy_client_test`, `chat_test`, `load_test`, `contract_gateway_test`.
- wirecore 프로젝트 9개: `wirecore_logging`, `wirecore_link`, `wirecore_proto`, `wirecore_backend`,
  `wirecore_echo`, `EchoServer`, `wirecore_gateway`, `wirecore_app`, `GatewayServer`.
- 솔루션 폴더는 프로젝트를 역할로 묶는다. 새 프로젝트는 역할에 맞는 곳에 넣는다:
  - `wirecore`: wirecore의 라이브러리 6개. `wirecore_echo`는 뺀다.
  - `bench`: `EchoServer`와 `wirecore_echo`. gateway를 재는 뒷단이다.
  - `tests`: 테스트 프로젝트 5개.
  - 폴더 없음: `GatewayServer`와 strandwire의 나머지 프로젝트.
- 구성 `Debug|x64` / `Release|x64`, 툴셋 v143.
- vcxproj 파일은 각 소스 폴더에 있다. 출력: `build\vs\<Configuration>\bin\`.

**새 PC에서는 먼저 wirecore의 스크립트로 protobuf와 libzmq를 한 번 설치한다.** wirecore의 protobuf나 libzmq
버전이 바뀌면 다시 실행한다.

```
powershell -ExecutionPolicy Bypass -File third_party\wirecore\tools\build_protobuf.ps1
powershell -ExecutionPolicy Bypass -File third_party\wirecore\tools\build_zmq.ps1
& "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" strandwire.sln /m /p:Configuration=Debug /p:Platform=x64
.\build\vs\Debug\bin\chat_test.exe
```

- 두 스크립트는 PATH의 `cmake`를 쓴다. `cmake`가 PATH에 없으면 "Developer PowerShell for VS 2022"에서 실행한다.
- 빌드한 실행 파일이 떠 있으면 그 구성의 링크가 `LNK1104`나 `LNK1201`로 실패한다. 먼저 끝낸다.

protobuf와 libzmq:

- 솔루션은 이것들을 빌드하지 않는다. 설치된 결과물을 링크한다.
- 스크립트는 Debug와 Release를 `third_party\wirecore\third_party\_install\`에 설치한다:
  `protobuf\<Configuration>\`(`bin\protoc.exe`, `lib\libprotobuf(d).lib`, `include\`)와
  `libzmq\<Configuration>\`(`lib\libzmq.lib`, `include\`).
- 설치본이 없으면 빌드가 스크립트를 실행하라는 메시지와 함께 실패한다.
- 설치 폴더와 `third_party\_build\`는 wirecore가 gitignore한다.

설정:

- 공유 설정은 props 파일 두 개에 있다. 값은 루트 `CMakeLists.txt`와 같게 유지한다.
  - `strandwire.config.props` - `third_party\wirecore\wirecore.config.props`(툴셋, 문자 집합, 디버그 런타임)를
    import한다. `Microsoft.Cpp.props`보다 먼저 import된다.
  - `strandwire.props` - `third_party\wirecore\wirecore.props`(include 경로, 전처리기 정의, C++20,
    `/W4 /utf-8`, 출력 디렉터리, protobuf와 libzmq 경로와 링크)를 import한다. 저장소 루트 include 경로와
    `ProtoLib`의 생성 코드 폴더만 더한다.
- `Directory.Build.props`가 wirecore를 포함한 모든 프로젝트의 출력을 `build\vs\`로 보낸다. 예외는 wirecore가 자기
  `.proto`에서 생성한 코드다. `third_party\wirecore\build\vs\gen\`에 남는다.
- 개별 vcxproj에는 컴파일러 옵션을 두지 않는다. props를 고친다.
  유일한 예외는 생성 코드의 경고를 끄는 `ProtoLib.vcxproj`다.
- protobuf 헤더, 생성 코드 폴더, `third_party\wirecore\third_party\spdlog\include`는 `ExternalIncludePath`에 있어
  `/W4` 경고에서 제외된다.
- 경로는 `$(SolutionDir)`가 아니라 props 파일 기준 상대 경로라서 vcxproj 하나만으로도 빌드된다.
- 미리 컴파일된 헤더는 쓰지 않는다.

참조:

- spdlog는 header-only라서 사전 빌드 단계가 없다.
- 로그를 쓰는 실행 파일은 `wirecore_logging`을 직접 참조한다. `ProtoLib`를 쓰는 실행 파일은 그것을 직접 참조한다.
- 정적 라이브러리가 다른 정적 라이브러리를 참조하는 것은 빌드 순서 때문이다(`LinkLibraryDependencies=false`).
  라이브러리는 합쳐지지 않는다.

소스 파일을 추가하거나 지우면 세 곳(`CMakeLists.txt`, `.vcxproj`, `.vcxproj.filters`)을 건드린다. 어긋나면 CTest
`check_vs_sync`가 실패한다. 절차는 아래 "변경 절차"에 있다.

### GitHub Actions

`.github/workflows/ci.yml`이 세 CMake 프리셋을 빌드하고 CTest 테스트 여섯을 돌린다.

| 잡 | 러너 | 컴파일러 | CMake |
|---|---|---|---|
| `windows-msvc` | `windows-latest` | MSVC (러너의 최신 VS) | latest |
| `linux` | `ubuntu-22.04` | g++ 11 | 3.21.x (선언한 최소 버전) |
| `macos` | `macos-latest` | Apple clang | latest |

- 트리거: 공개 저장소 `master`로의 push와 pull request, 그리고 수동 실행(`workflow_dispatch`).
- `*.md`, `docs/*.svg`, `LICENSE`, `NOTICE`만 바뀐 push나 pull request는 실행하지 않는다(`paths-ignore`).
- Windows: vswhere가 Visual Studio를 찾고 `vcvars64.bat`이 Ninja 프리셋에 필요한 개발자 환경을 잡는다.
- Linux와 macOS는 컴파일 결과를 ccache로 실행 사이에 보관한다. 빌드 시간의 대부분은 protobuf다.
- VS 솔루션은 아직 CI에서 빌드하지 않는다.
- `macos` 잡은 러너를 기다리다 단계 하나 없이 취소될 수 있다
  (`The job was not acquired by Runner of type hosted`). GitHub의 macOS 러너 용량 문제이고 코드 문제가 아니다.
  그 잡만 다시 돌린다: `gh run rerun <run-id> --failed`.

## 실행

두 서버를 저장소 루트에서, 각각 자기 터미널에서 돌린다. 예제 파일은 서로 맞는다: `ChatServer`는 19200번에서 gateway를,
`GatewayServer`는 10000번에서 클라이언트를 받는다.

```
.\build\windows-msvc\bin\ChatServer.exe --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer\chat_config.example.json
.\build\windows-msvc\bin\GatewayServer.exe --ip 127.0.0.1 --sid 0.0.2.1 --config ChatServer\gateway_config.example.json
.\build\windows-msvc\bin\NetworkClient.exe 127.0.0.1 10000 <name>     # a line = one chat message, quit = exit
.\build\windows-msvc\bin\DummyClient.exe --ip 127.0.0.1 --port 10000 --session 100 --duration 10
```

Linux와 macOS에서:

```
./build/linux/bin/ChatServer --ip 127.0.0.1 --sid 0.0.11.1 --config ChatServer/chat_config.example.json
./build/linux/bin/GatewayServer --ip 127.0.0.1 --sid 0.0.2.1 --config ChatServer/gateway_config.example.json
```

- 순서는 상관없다. gateway가 `ChatServer`에 닿을 때까지 계속 시도한다. 그 전까지 클라이언트는 FAILED를 받는다
  (`docs/startup.ko.md`).
- Ctrl+C가 서버를 깨끗하게 멈춘다.
- 두 파일의 키: `docs/architecture.ko.md`, "ChatServer"와 wirecore의 `docs/architecture.ko.md`, "GatewayServer".
- gateway 예제는 `backlog`를 128, `max_sessions`를 150으로 둔다. 그래서 macOS의 기본 한도에서 시작한다. 세션을 더
  받으려면 `max_sessions`를 올린다. `ulimit -n`이 `max_sessions` + 64 + 스레드마다 2 + 뒷단마다 3보다 작으면
  gateway가 시작을 거부한다. 예제에서는 225다.
- `--ip`의 기본값은 클라이언트에게 모든 인터페이스다. 두 서버 사이의 link에는 암호화도 인증도 없다. `ChatServer`는
  사설 주소에 둔다.
- 두 클라이언트의 옵션:
  - `--log-level trace|debug|info|warn|error|fatal|off` (기본 info).
  - `--log-dir <folder>` (기본 없음 = 콘솔만).
- DummyClient의 세션별 `LOGIN OK`는 debug 레벨이라 기본으로는 숨겨진다.
- DummyClient는 `--report-sec`초마다(기본 5) 진행 줄을 로그한다.
- DummyClient는 `--duration` 초 뒤에, 0이면 Ctrl+C에 끝난다. 모든 세션이 로그인했으면 종료 코드 0.
  `--interval-ms`(기본 1000)는 세션별 채팅 주기다.
- `tools/bench_gateway.sh`는 `ChatServer`나 `EchoServer`를 둔 `GatewayServer`를 측정한다. Linux 전용이다
  (`docs/benchmark.ko.md`). `tools/bench.sh`는 `bench/`의 비교 서버를 측정한다.
- NetworkClient에 stdin을 파이프로 넣으려면 git bash를 쓴다:
  `(sleep 1; echo hello; sleep 1; echo quit) | ./NetworkClient.exe 127.0.0.1 10000 alice`.
  PowerShell 5.1의 스크립트 블록 파이프는 네이티브 프로세스의 stdin에 제때 닿지 않아 멈춘다.
- 스크립트에서 Windows 서버 멈추기: git bash의 `kill -INT`는 콘솔 프로세스에 닿지 않는다.
  `CREATE_NO_WINDOW`로 띄운 도우미에서 `AttachConsole` + `GenerateConsoleCtrlEvent`로 진짜 Ctrl+C를 보낸다.
  Linux와 macOS는 `kill -INT`나 `kill -TERM`을 받는다.

## 변경 절차

**소스 파일 추가/삭제.** 세 곳을 고친다: 해당 `CMakeLists.txt`, `.vcxproj`, `.vcxproj.filters`.

- CTest `check_vs_sync`가 vcxproj의 `ClCompile` 목록과 CMake 타깃의 `SOURCES`를 비교해 어긋나면 실패한다.
- `ProtoLib`는 `CustomBuild`의 `.proto` 목록을 비교한다.
- 새 프로젝트(타깃)는 `tests/CMakeLists.txt`의 검사 목록과 `.sln`에도 추가한다.
- 개별 vcxproj에 컴파일러 옵션을 두지 않는다. `strandwire.props` / `strandwire.config.props`를 고치고 값을 루트
  `CMakeLists.txt`와 같게 유지한다. 유일한 예외는 생성 코드의 경고를 끄는 `ProtoLib.vcxproj`다.

**`.proto` 추가.** `ProtoLib/CMakeLists.txt`의 `STRANDWIRE_PROTO_FILES`, `ProtoLib.vcxproj`의
`CustomBuild`/`ClCompile`, `.filters`에 추가한다. 패키지와 메시지 이름이 msgid를 결정한다: **이름을 바꾸면
와이어 계약이 바뀐다.** 규약(`docs/protocol.ko.md` 8절): proto2, 소문자 snake_case, 접미사 `_req`/`_res`/`_noti`,
응답의 첫 필드는 `required int32 error_code_ = 1`, 에러 코드는 도메인별 100 단위 범위.

**변경 검증.** Windows에서 CMake와 VS 솔루션으로, Linux(WSL2)에서 빌드하고 CTest 테스트 여섯을 돌린다. Mac이
켜져 있으면 macOS 검사도 돌린다. Mac의 저장소는 GitHub 클론이므로 먼저 push한다.
공개한 뒤에는 공개 `master`의 GitHub Actions 실행 결과를 확인한다.

메시지 추가, 와이어 변경, 설정 키 추가: `docs/architecture.ko.md`의 "변경 절차".
