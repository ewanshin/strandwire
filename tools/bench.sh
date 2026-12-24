#!/usr/bin/env bash
# Runs NetworkServer and DummyClient for every threads x sessions x clients combination and prints a
# Markdown table. Server and clients run on the same machine over loopback. With --clients K the
# sessions are split over K DummyClient processes that run at the same time. --server runs another
# server instead of NetworkServer, as `<command> --ip 127.0.0.1 --port <port> --threads <threads>`.
# --rooms and --chats-per-room go to DummyClient, --max-members to the server's room_config. The servers
# under bench/ have no rooms: run them with --rooms 0.
# Usage: tools/bench.sh [--bin <dir>] [--threads "1 2 4 8"] [--sessions "100 300 1000"] [--clients "1"]
#                       [--duration 20] [--interval-ms 1000] [--repeat 3] [--port 18765] [--server <command>]
#                       [--rooms 10] [--chats-per-room 10] [--max-members 300]
#
# NetworkServer와 DummyClient를 threads x sessions x clients 조합마다 띄우고 Markdown 표를 출력한다.
# 서버와 클라이언트는 같은 기계에서 루프백으로 돈다. --clients K이면 세션을 동시에 도는
# DummyClient 프로세스 K개에 나눈다. --server는 NetworkServer 대신 다른 서버를
# `<명령> --ip 127.0.0.1 --port <포트> --threads <스레드 수>`로 띄운다.
# --rooms와 --chats-per-room은 DummyClient에, --max-members는 서버의 room_config에 간다. bench/의
# 서버들은 방이 없으므로 --rooms 0으로 돌린다.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
case "$(uname -s)" in
    Darwin) bin="$root/build/macos-release/bin" ;;
    *) bin="$root/build/linux-release/bin" ;;
esac
threads="1 2 4 8"
sessions="100 300 1000"
clients="1"
duration=20
interval=1000
repeat=3
port=18765
server=""
rooms=10
chats_per_room=10
max_members=300

while [ $# -gt 0 ]; do
    case "$1" in
        --bin) bin="$2" ;;
        --threads) threads="$2" ;;
        --sessions) sessions="$2" ;;
        --clients) clients="$2" ;;
        --duration) duration="$2" ;;
        --interval-ms) interval="$2" ;;
        --repeat) repeat="$2" ;;
        --port) port="$2" ;;
        --server) server="$2" ;;
        --rooms) rooms="$2" ;;
        --chats-per-room) chats_per_room="$2" ;;
        --max-members) max_members="$2" ;;
        *) echo "unknown option: $1" >&2; exit 1 ;;
    esac
    shift 2
done

# Every session is one socket on each side. macOS's default soft limit of 256 descriptors makes the
# server fail accept with "too many open files" at about 250 sessions; raise it for both processes.
#
# 세션 하나는 양쪽에 소켓 하나씩이다. macOS의 기본 소프트 한도 256개이면 세션 약 250개에서 서버의
# accept가 "too many open files"로 실패한다. 두 프로세스 모두를 위해 한도를 올린다.
ulimit -n 10240 2>/dev/null || ulimit -n "$(ulimit -Hn)" 2>/dev/null || true
echo "open file limit: $(ulimit -n)" >&2
echo "rooms=$rooms chats_per_room=$chats_per_room max_members=$max_members" >&2

work="$(mktemp -d)"
server_pid=""

# SIGINT, then SIGKILL if the server is still running after 5 seconds.
# SIGINT를 보내고, 5초 뒤에도 서버가 돌고 있으면 SIGKILL을 보낸다.
stop_server()
{
    [ -n "$server_pid" ] || return 0
    kill -INT "$server_pid" 2>/dev/null || true
    for _ in 1 2 3 4 5 6 7 8 9 10; do
        kill -0 "$server_pid" 2>/dev/null || break
        sleep 0.5
    done
    if kill -0 "$server_pid" 2>/dev/null; then
        echo "server did not stop on SIGINT; killing it" >&2
        kill -KILL "$server_pid" 2>/dev/null || true
    fi
    wait "$server_pid" 2>/dev/null || true
    server_pid=""
}

cleanup()
{
    stop_server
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
    grep . | sort -n | awk '{ v[NR] = $1 } END { if (NR) print v[int((NR + 1) / 2)]; else print 0 }'
}

# CPU seconds (user + system) a process has used so far. Linux reads /proc; macOS parses ps's
# [[dd-]hh:]mm:ss.cc.
#
# 프로세스가 지금까지 쓴 CPU 초(user + system). Linux는 /proc을 읽고, macOS는 ps의
# [[dd-]hh:]mm:ss.cc를 파싱한다.
cpu_seconds()
{
    if [ -r "/proc/$1/stat" ]; then
        awk -v hz="$(getconf CLK_TCK)" '{ sub(/.*\) /, ""); print ($12 + $13) / hz }' "/proc/$1/stat"
    else
        ps -o time= -p "$1" | tr -d ' ' | awk -F'[-:]' '{ s = 0; m = 1; for (i = NF; i >= 1; i--) { s += $i * m; m = (i == NF - 2) ? 24 * 3600 : m * 60 } print s }'
    fi
}

# Server memory in MB: the peak since the server started on Linux (it runs for one thread count), the
# current size on macOS.
#
# 서버 메모리(MB): Linux는 서버가 시작한 뒤의 최대값(서버는 스레드 수 하나 동안 돈다), macOS는 현재 크기.
rss_mb()
{
    if [ -r "/proc/$1/status" ]; then
        awk '/^VmHWM:/ { printf "%.0f", $2 / 1024 }' "/proc/$1/status"
    else
        ps -o rss= -p "$1" | awk '{ printf "%.0f", $1 / 1024 }'
    fi
}

# "connected" is the fewest sessions still connected at the end of any repeat; fewer than "sessions"
# means the server closed some (for example on send queue overflow).
#
# "connected"는 반복 실행 중 끝까지 연결이 남은 세션 수의 최솟값이다. "sessions"보다 작으면 서버가
# 일부를 닫았다는 뜻이다(예: 송신 큐 넘침).
echo "| threads | sessions | clients | interval ms | chats_received/s | latency p50 ms | latency p99 ms | server CPU % | client CPU % (max) | all logged in | connected | server MB |"
echo "|---|---|---|---|---|---|---|---|---|---|---|---|"

# The server refuses to start when backlog or max_sessions exceed the OS limits. 128 is allowed
# everywhere (the client processes start 0.25 s apart, so the queue never fills); max_sessions is the
# largest --sessions of the sweep, a total that the client processes split, which the raised file
# limit above holds.
#
# 서버는 backlog나 max_sessions가 OS 한도를 넘으면 시작을 거부한다. 128은 어디서나 허용된다(클라이언트
# 프로세스를 0.25초 간격으로 시작하므로 큐가 차지 않는다). max_sessions는 sweep에서 가장 큰
# --sessions이며(클라이언트 프로세스들이 나눠 갖는 합계), 위에서 올린 파일 한도가 담는다.
max_sessions="$(echo "$sessions" | tr ' ' '\n' | awk '$1 + 0 > m { m = $1 + 0 } END { print m }')"

for t in $threads; do
    printf '{"listen_config":{"port":%s,"threads":%s,"backlog":128,"max_sessions":%s},"room_config":{"max_members":%s},"log_config":{"level":"warn"}}\n' \
        "$port" "$t" "$max_sessions" "$max_members" > "$work/server.json"
    if [ -n "$server" ]; then
        # word splitting is intended: the command may carry its own arguments (node <script>)
        # 단어 분리는 의도한 것이다: 명령이 자기 인자를 가질 수 있다(node <스크립트>)
        # shellcheck disable=SC2086
        $server --ip 127.0.0.1 --port "$port" --threads "$t" > "$work/server.log" 2>&1 &
    else
        "$bin/NetworkServer" --ip 127.0.0.1 --config "$work/server.json" > "$work/server.log" 2>&1 &
    fi
    server_pid=$!
    sleep 1
    if ! kill -0 "$server_pid" 2>/dev/null; then
        echo "server did not start:" >&2
        cat "$work/server.log" >&2
        exit 1
    fi

    for n in $sessions; do
        for k in $clients; do
            tp=""; p50=""; p99=""; scpu=""; ccpu=""; ok="yes"; conn="$n"
            for r in $(seq "$repeat"); do
                # Split n sessions over k processes; the first n % k processes get one more.
                # 세션 n개를 프로세스 k개에 나눈다. 앞의 n % k개 프로세스가 하나씩 더 받는다.
                cpu0="$(cpu_seconds "$server_pid")"
                first=1001
                pids=""
                for c in $(seq 0 $((k - 1))); do
                    per=$((n / k + (c < n % k ? 1 : 0)))
                    # set +e: bash 3.2 (macOS) would leave the subshell before `time` writes its line
                    # when DummyClient exits non-zero.
                    #
                    # set +e: bash 3.2(macOS)는 DummyClient가 0이 아닌 코드로 끝나면 `time`이 줄을 쓰기
                    # 전에 서브셸을 빠져나간다.
                    (
                        set +e
                        TIMEFORMAT='%R %U %S'
                        { time "$bin/DummyClient" --ip 127.0.0.1 --port "$port" --session "$per" \
                            --duration "$duration" --interval-ms "$interval" --first-index "$first" \
                            --rooms "$rooms" --chats-per-room "$chats_per_room" \
                            > "$work/out.$c" 2> "$work/err.$c"; } 2> "$work/time.$c"
                        rc=$?
                        exit $rc
                    ) &
                    pids="$pids $!"
                    first=$((first + per))
                    # Stagger the processes: on macOS, several processes connecting at the same instant
                    # get "connection reset by peer" for some sessions.
                    #
                    # 프로세스 시작을 엇갈린다. macOS에서는 여러 프로세스가 같은 순간에 연결하면 일부
                    # 세션이 "connection reset by peer"를 받는다.
                    if [ "$c" -lt $((k - 1)) ]; then
                        sleep 0.25
                    fi
                done
                for p in $pids; do
                    wait "$p" || ok="no"
                done
                cpu1="$(cpu_seconds "$server_pid")"

                # Sum throughput; p50 = median of the processes' p50; p99 = max of their p99, an upper
                # bound of the combined p99 when every process has the same number of samples.
                #
                # 처리량은 합. p50은 프로세스별 p50의 중앙값. p99는 프로세스별 p99의 최댓값이며, 프로세스마다
                # 표본 수가 같으면 합친 p99의 상한이다.
                run_tp=0; run_p50=""; run_p99=0; run_ccpu=0; run_conn=0; wall=0
                for c in $(seq 0 $((k - 1))); do
                    line="$(tail -1 "$work/out.$c")"
                    read -r real user sys < "$work/time.$c" || { real=1; user=0; sys=0; }
                    run_conn=$((run_conn + $(field "$line" connected | grep . || echo 0)))
                    run_tp="$(awk -v a="$run_tp" -v b="$(field "$line" throughput_msg_per_s)" 'BEGIN { print a + b }')"
                    run_p50="$run_p50 $(field "$line" latency_p50_ms)"
                    run_p99="$(awk -v a="$run_p99" -v b="$(field "$line" latency_p99_ms)" 'BEGIN { print (b > a) ? b : a }')"
                    run_ccpu="$(awk -v a="$run_ccpu" -v r="$real" -v u="$user" -v s="$sys" \
                        'BEGIN { v = (u + s) / r * 100; print (v > a) ? v : a }')"
                    wall="$(awk -v a="$wall" -v r="$real" 'BEGIN { print (r > a) ? r : a }')"
                done
                if [ "$run_conn" -lt "$conn" ]; then
                    conn="$run_conn"
                fi
                # the server's CPU window spans the staggered starts too
                # 서버 CPU 구간에는 엇갈린 시작 시간도 들어간다
                wall="$(awk -v w="$wall" -v k="$k" 'BEGIN { print w + (k - 1) * 0.25 }')"
                tp="$tp $run_tp"
                p50="$p50 $(echo "$run_p50" | tr ' ' '\n' | median)"
                p99="$p99 $run_p99"
                ccpu="$ccpu $run_ccpu"
                scpu="$scpu $(awk -v a="$cpu0" -v b="$cpu1" -v w="$wall" 'BEGIN { print (b - a) / w * 100 }')"
            done
            printf '| %s | %s | %s | %s | %.0f | %s | %s | %.0f | %.0f | %s | %s | %s |\n' "$t" "$n" "$k" "$interval" \
                "$(echo "$tp" | tr ' ' '\n' | median)" \
                "$(echo "$p50" | tr ' ' '\n' | median)" \
                "$(echo "$p99" | tr ' ' '\n' | median)" \
                "$(echo "$scpu" | tr ' ' '\n' | median)" \
                "$(echo "$ccpu" | tr ' ' '\n' | median)" "$ok" "$conn" "$(rss_mb "$server_pid")"
        done
    done

    stop_server
done
