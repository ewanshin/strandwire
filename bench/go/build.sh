#!/usr/bin/env bash
# Builds the Go comparison server. Generates chatpb/ from ProtoLib/chat.proto with the main build's protoc
# and protoc-gen-go, then builds. Output: <build>/bench/go_chat.
# Usage: bench/go/build.sh [<build dir>]   (default build/linux-release, or build/macos-release on macOS)
#
# Go 비교 서버를 빌드한다. 메인 빌드의 protoc와 protoc-gen-go로 ProtoLib/chat.proto에서 chatpb/를 만들고
# 빌드한다. 결과: <build>/bench/go_chat.
# 사용법: bench/go/build.sh [<빌드 폴더>]   (기본 build/linux-release, macOS에서는 build/macos-release)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
case "$(uname -s)" in
    Darwin) build="${1:-$root/build/macos-release}" ;;
    *) build="${1:-$root/build/linux-release}" ;;
esac

protoc="$(ls "$build"/bin/protoc* 2>/dev/null | head -1 || true)"
if [ -z "$protoc" ]; then
    echo "missing protoc in $build/bin: build the Release preset first" >&2
    exit 1
fi

# protoc-gen-go at the version go.mod pins, installed next to the build output
# go.mod가 고정한 버전의 protoc-gen-go. 빌드 결과 옆에 설치한다
export GOBIN="$build/bench/gobin"
(cd "$here" && go install google.golang.org/protobuf/cmd/protoc-gen-go)

mkdir -p "$here/chatpb"
PATH="$GOBIN:$PATH" "$protoc" -I "$root/ProtoLib" --go_out="$here/chatpb" --go_opt=paths=source_relative \
    --go_opt=Mchat.proto=benchchat/chatpb "$root/ProtoLib/chat.proto"
(cd "$here" && go build -trimpath -o "$build/bench/go_chat" .)
echo "built $build/bench/go_chat"
