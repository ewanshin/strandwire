#!/usr/bin/env bash
# Runs NetworkServer and DummyClient for every threads x sessions combination and prints a
# Markdown table. Server and client run on the same machine over loopback.
# Usage: tools/bench.sh [--bin <dir>] [--threads "1 2 4 8"] [--sessions "100 300 1000"]
#                       [--duration 20] [--interval-ms 1000] [--repeat 3] [--port 18765]
#
# NetworkServer와 DummyClient를 threads x sessions 조합마다 띄우고 Markdown 표를 출력한다.
# 서버와 클라이언트는 같은 기계에서 루프백으로 돈다.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
bin="$root/build/macos/bin"
threads="1 2 4 8"
sessions="100 300 1000"
duration=20
interval=1000
repeat=3
port=18765

while [ $# -gt 0 ]; do
    case "$1" in
        --bin) bin="$2" ;;
        --threads) threads="$2" ;;
        --sessions) sessions="$2" ;;
        --duration) duration="$2" ;;
        --interval-ms) interval="$2" ;;
        --repeat) repeat="$2" ;;
        --port) port="$2" ;;
        *) echo "unknown option: $1" >&2; exit 1 ;;
    esac
    shift 2
done

work="$(mktemp -d)"
server_pid=""
cleanup()
{
    [ -n "$server_pid" ] && kill -INT "$server_pid" 2>/dev/null || true
    rm -rf "$work"
}
trap cleanup EXIT

# key=value from the DummyClient statistics line
# DummyClient 통계 줄의 key=value
field()
{
    echo "$1" | tr ' ' '\n' | awk -F= -v k="$2" '$1 == k { print $2 }'
}

# median of the numbers on stdin
# 표준입력 숫자들의 중앙값
median()
{
    sort -n | awk '{ v[NR] = $1 } END { if (NR) print v[int((NR + 1) / 2)]; else print 0 }'
}

echo "| threads | sessions | interval ms | chats_received/s | latency p50 ms | latency p99 ms | logged in |"
echo "|---|---|---|---|---|---|---|"

for t in $threads; do
    printf '{"listen_config":{"port":%s,"threads":%s},"log_config":{"level":"warn"}}\n' "$port" "$t" > "$work/server.json"
    "$bin/NetworkServer" --ip 127.0.0.1 --config "$work/server.json" > "$work/server.log" 2>&1 &
    server_pid=$!
    sleep 1

    for n in $sessions; do
        tp=""; p50=""; p99=""; ok="yes"
        for r in $(seq "$repeat"); do
            line="$("$bin/DummyClient" --ip 127.0.0.1 --port "$port" --session "$n" --duration "$duration" \
                --interval-ms "$interval" | tail -1)" || ok="no"
            tp="$tp $(field "$line" throughput_msg_per_s)"
            p50="$p50 $(field "$line" latency_p50_ms)"
            p99="$p99 $(field "$line" latency_p99_ms)"
        done
        printf '| %s | %s | %s | %s | %s | %s | %s |\n' "$t" "$n" "$interval" \
            "$(echo "$tp" | tr ' ' '\n' | grep . | median)" \
            "$(echo "$p50" | tr ' ' '\n' | grep . | median)" \
            "$(echo "$p99" | tr ' ' '\n' | grep . | median)" "$ok"
    done

    kill -INT "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
    server_pid=""
done
