#!/usr/bin/env bash
# Builds the asio comparison server against the main build's protobuf and generated chat.pb.
# Run the Release preset first. Output: <build>/bench/asio_chat.
# Usage: bench/asio/build.sh [<build dir>]   (default build/linux-release, or build/macos-release on macOS)
#
# 메인 빌드의 protobuf와 생성된 chat.pb로 asio 비교 서버를 빌드한다. Release 프리셋을 먼저 빌드한다.
# 결과: <build>/bench/asio_chat.
# 사용법: bench/asio/build.sh [<빌드 폴더>]   (기본 build/linux-release, macOS에서는 build/macos-release)
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
case "$(uname -s)" in
    Darwin) build="${1:-$root/build/macos-release}" ;;
    *) build="${1:-$root/build/linux-release}" ;;
esac
cxx="${CXX:-c++}"

for f in "$build/ProtoLib/gen/chat.pb.h" "$build/ProtoLib/libProtoLib.a" "$build/third_party/wirecore/third_party/protobuf/libprotobuf.a"; do
    if [ ! -f "$f" ]; then
        echo "missing $f: build the Release preset first" >&2
        exit 1
    fi
done

mkdir -p "$build/bench"
"$cxx" -std=c++20 -O2 -DNDEBUG -DASIO_STANDALONE -DASIO_NO_DEPRECATED \
    -I "$root/third_party/wirecore/third_party/asio/include" -I "$build/ProtoLib/gen" -isystem "$root/third_party/wirecore/third_party/protobuf/src" \
    "$root/bench/asio/main.cpp" "$build/ProtoLib/libProtoLib.a" "$build/third_party/wirecore/third_party/protobuf/libprotobuf.a" \
    -pthread -o "$build/bench/asio_chat"
echo "built $build/bench/asio_chat"
