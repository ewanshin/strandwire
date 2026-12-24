#!/usr/bin/env bash
# Builds the Rust comparison server with the main build's protoc. Cargo's own output goes to
# <build>/bench/rust-target. Output: <build>/bench/rust_chat.
# Usage: bench/rust/build.sh [<build dir>]   (default build/linux-release, or build/macos-release on macOS)
#
# 메인 빌드의 protoc로 Rust 비교 서버를 빌드한다. cargo 자체 출력은 <build>/bench/rust-target에 둔다.
# 결과: <build>/bench/rust_chat.
# 사용법: bench/rust/build.sh [<빌드 폴더>]   (기본 build/linux-release, macOS에서는 build/macos-release)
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

export PROTOC="$protoc"
export CARGO_TARGET_DIR="$build/bench/rust-target"
cargo build --release --locked --manifest-path "$here/Cargo.toml"
mkdir -p "$build/bench"
cp "$CARGO_TARGET_DIR/release/rust_chat" "$build/bench/rust_chat"
echo "built $build/bench/rust_chat"
