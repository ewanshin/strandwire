#!/usr/bin/env bash
# Installs the Node.js comparison server's packages at the versions package-lock.json pins. There is
# nothing to compile; run it with `node bench/node/server.js`.
# Usage: bench/node/build.sh
#
# Node.js 비교 서버의 패키지를 package-lock.json이 고정한 버전으로 설치한다. 컴파일할 것은 없다.
# `node bench/node/server.js`로 실행한다.
# 사용법: bench/node/build.sh
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
(cd "$here" && npm ci --no-audit --no-fund)
node -e "require('$here/node_modules/protobufjs')" && echo "ready: node $here/server.js"
