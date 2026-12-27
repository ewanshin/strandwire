#!/usr/bin/env bash
# Runs GatewayServer, its backend (EchoServer(s), or ChatServer with --mode chat) and DummyClient processes over
# loopback on Linux and prints one Markdown table row per gateway thread count x session count. Each value is the median of --repeat runs; every run starts its own
# servers. The options and columns are described in docs/benchmark.md.
# Usage: tools/bench_gateway.sh [--bin <dir>] [--mode echo|sink|multicast|idle|chat] [--threads "1 2 4 8"]
#                               [--backend-threads 4] [--echo-servers 1] [--sessions "1000"] [--clients 8]
#                               [--window 1] [--interval-ms 1000] [--payload-bytes 32] [--group-size 100]
#                               [--duration 20] [--repeat 3] [--port 19100] [--bind-aliases 1]
#                               [--shard-hash mixed|identity] [--gateway-log-level warn|info]
#                               [--rooms 0] [--chats-per-room 10]
#
# Linux에서 GatewayServer, 그 뒷단(EchoServer들, --mode chat이면 ChatServer), DummyClient 프로세스를 루프백으로
# 띄우고, gateway 스레드 수 x 세션 수마다 Markdown 표 한 행을 출력한다. 값은 --repeat번 실행의 중앙값이며, 실행마다 서버를 새로 띄운다. 옵션과 열은
# docs/benchmark.md에 있다.
set -euo pipefail
export LC_ALL=C

die()
{
    echo "bench_gateway: $*" >&2
    exit 1
}

root="$(cd "$(dirname "$0")/.." && pwd)"
bin="$root/build/linux-release/bin"
mode="echo"
threads="1 2 4 8"
backend_threads=4
echo_servers=1
sessions="1000"
clients=8
window=""
interval=1000
payload=32
group_size=100
duration=20
repeat=3
port=19100
bind_aliases=1
shard_hash=""
gateway_log_level=info
rooms=0
chats_per_room=10
# the options that were given
# 명령줄에 준 옵션
given=" "

while [ $# -gt 0 ]; do
    [ $# -ge 2 ] || die "$1: missing value"
    case "$1" in
        --bin) bin="$2" ;;
        --mode) mode="$2" ;;
        --threads) threads="$2" ;;
        --backend-threads) backend_threads="$2" ;;
        --echo-servers) echo_servers="$2" ;;
        --sessions) sessions="$2" ;;
        --clients) clients="$2" ;;
        --window) window="$2" ;;
        --interval-ms) interval="$2" ;;
        --payload-bytes) payload="$2" ;;
        --group-size) group_size="$2" ;;
        --rooms) rooms="$2" ;;
        --chats-per-room) chats_per_room="$2" ;;
        --duration) duration="$2" ;;
        --repeat) repeat="$2" ;;
        --port) port="$2" ;;
        --bind-aliases) bind_aliases="$2" ;;
        --shard-hash)
            [[ "$2" =~ ^(mixed|identity)$ ]] || die "--shard-hash must be mixed or identity, got '$2'"
            shard_hash="$2"
            ;;
        --gateway-log-level)
            [[ "$2" =~ ^(warn|info)$ ]] || die "--gateway-log-level must be warn or info, got '$2'"
            gateway_log_level="$2"
            ;;
        *) die "unknown option: $1" ;;
    esac
    given="$given$1 "
    shift 2
done

positive()
{
    [[ "$2" =~ ^[1-9][0-9]*$ ]] || die "$1 must be a positive integer, got '$2'"
}

case "$mode" in
    echo | multicast)
        window="${window:-1}"
        ;;
    # A sink never answers, so a closed loop would stop after the first window.
    # sink는 답하지 않으므로 closed-loop는 첫 창 뒤에 멈춘다.
    sink)
        window="${window:-0}"
        [ "$window" = 0 ] || die "--mode sink needs --window 0 (open loop)"
        ;;
    idle | chat) window="${window:-1}" ;;
    *) die "--mode must be echo, sink, multicast, idle or chat" ;;
esac
# An option that the mode does not use is an error, so that no run looks like it was measured with it.
# 모드가 쓰지 않는 옵션은 오류다. 그 값으로 잰 것처럼 보이는 실행이 없게 한다.
not_for()
{
    case "$given" in
        *" $1 "*) die "$1 does not apply to $2" ;;
    esac
}
case "$mode" in
    chat)
        not_for --window "--mode chat"
        not_for --payload-bytes "--mode chat"
        if [ "$rooms" = 0 ]; then
            not_for --chats-per-room "fixed rooms (no --rooms)"
        else
            not_for --group-size "--rooms"
        fi
        ;;
    *)
        not_for --rooms "--mode $mode"
        not_for --chats-per-room "--mode $mode"
        [ "$mode" = multicast ] || not_for --group-size "--mode $mode"
        if [ "$mode" = idle ]; then
            not_for --window "--mode idle"
            not_for --payload-bytes "--mode idle"
            not_for --interval-ms "--mode idle"
        elif [ "$window" != 0 ]; then
            not_for --interval-ms "a closed loop (--window > 0)"
        fi
        ;;
esac
positive --backend-threads "$backend_threads"
positive --echo-servers "$echo_servers"
positive --clients "$clients"
positive --interval-ms "$interval"
positive --payload-bytes "$payload"
positive --group-size "$group_size"
positive --duration "$duration"
positive --repeat "$repeat"
positive --port "$port"
positive --bind-aliases "$bind_aliases"
[[ "$window" =~ ^[0-9]+$ ]] || die "--window must be >= 0, got '$window'"
[[ "$rooms" =~ ^[0-9]+$ ]] || die "--rooms must be >= 0, got '$rooms'"
[[ "$chats_per_room" =~ ^[0-9]+$ ]] || die "--chats-per-room must be >= 0, got '$chats_per_room'"
[ -n "${threads// /}" ] || die "--threads is empty"
[ -n "${sessions// /}" ] || die "--sessions is empty"
for t in $threads; do
    positive --threads "$t"
done
for n in $sessions; do
    positive --sessions "$n"
    [ "$n" -ge "$clients" ] || die "--sessions $n is below --clients $clients"
done
[ "$bind_aliases" -le 253 ] || die "--bind-aliases must be 1..253"

backend=EchoServer
# The room size one client process gets. DummyClient numbers the rooms of every process from 1, so a room of
# --group-size members takes group_size / clients of them from each process.
#
# 클라이언트 프로세스 하나가 받는 방 크기. DummyClient는 프로세스마다 방 번호를 1부터 매기므로, --group-size명의 방은
# 프로세스마다 group_size / clients명씩 받는다.
room_size=0
max_members=300
if [ "$mode" = chat ]; then
    backend=ChatServer
    [ "$echo_servers" = 1 ] || die "--mode chat runs one ChatServer: --echo-servers must be 1"
    [ -z "$shard_hash" ] || die "--mode chat has no --shard-hash"
    if [ "$rooms" = 0 ]; then
        [ $((group_size % clients)) = 0 ] || die "--group-size $group_size is not a multiple of --clients $clients"
        for n in $sessions; do
            [ $((n % group_size)) = 0 ] || die "--sessions $n is not a multiple of --group-size $group_size"
        done
        room_size=$((group_size / clients))
        max_members="$group_size"
    fi
fi

[ "$(uname -s)" = Linux ] || die "Linux only (reads /proc)"
for exe in "$backend" GatewayServer DummyClient; do
    [ -x "$bin/$exe" ] || die "$bin/$exe not found: build the linux-release preset or pass --bin"
done

# Check every limit before anything starts. The soft descriptor limit goes up to the hard one without root.
# 무엇이든 띄우기 전에 한도를 모두 검사한다. soft 디스크립터 한도는 root 없이 hard까지 올라간다.
ulimit -Sn "$(ulimit -Hn)" 2>/dev/null || true
open_files="$(ulimit -Sn)"
max_total=0
max_threads=0
for n in $sessions; do
    [ "$n" -le "$max_total" ] || max_total="$n"
done
for t in $threads; do
    [ "$t" -le "$max_threads" ] || max_threads="$t"
done
client_need=$(((max_total + clients - 1) / clients + 64))
# sessions, a margin of 100 in max_sessions, and what the gateway reserves besides them (gateway_server.cpp)
# 세션, max_sessions의 여유 100, 그 밖에 gateway가 따로 잡는 수(gateway_server.cpp)
gateway_need=$((max_total + 100 + 64 + 2 * max_threads + 3 * echo_servers))
need=$((gateway_need > client_need ? gateway_need : client_need))
if [ "$open_files" != unlimited ] && [ "$open_files" -lt "$need" ]; then
    die "needs $need open files but the hard limit is $open_files. Raise it in this shell and run again:
  sudo prlimit --pid \$\$ --nofile=$need:$need"
fi

# One source address has at most ip_local_port_range ports to the gateway.
# 원본 주소 하나가 gateway로 쓸 수 있는 포트는 ip_local_port_range만큼이다.
read -r port_low port_high < /proc/sys/net/ipv4/ip_local_port_range
port_count=$((port_high - port_low + 1))
per_address=$(((max_total + clients - 1) / clients * ((clients + bind_aliases - 1) / bind_aliases)))
if [ "$per_address" -gt "$port_count" ]; then
    die "$per_address sessions per source address exceed net.ipv4.ip_local_port_range ($port_low-$port_high):" \
        "raise --bind-aliases (up to --clients) or --clients"
fi

# The gateway refuses a backlog above somaxconn. All sessions of a client process connect at once.
# gateway는 somaxconn보다 큰 backlog를 거부한다. 클라이언트 프로세스의 세션은 한꺼번에 연결한다.
backlog="$(cat /proc/sys/net/core/somaxconn)"
[ "$backlog" -le 4096 ] || backlog=4096

work="$(mktemp -d "$HOME/strandwire-bench.XXXXXX")"
gateway_pid=""
echo_pids=()

# SIGINT and wait. A server that writes its log at exit must not be killed; SIGKILL is only for one that hangs for
# 30 seconds, and then the run fails.
#
# SIGINT를 보내고 기다린다. 서버는 끝날 때 로그를 쓰므로 죽이면 안 된다. SIGKILL은 30초 동안 멈춰 있는 서버에만
# 쓰며, 그 실행은 실패한다.
stop_server()
{
    local pid="$1" name="$2" log="$3"
    kill -INT "$pid" 2>/dev/null || true
    for _ in $(seq 300); do
        kill -0 "$pid" 2>/dev/null || break
        sleep 0.1
    done
    if kill -0 "$pid" 2>/dev/null; then
        echo "bench_gateway: $name (pid $pid) did not stop on SIGINT; killing it. This run is discarded. Its log:" >&2
        tail -n 30 "$log" >&2
        kill -KILL "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
        return 1
    fi
    wait "$pid" 2>/dev/null || true
}

stop_servers()
{
    local k ok=0
    for ((k = 0; k < ${#echo_pids[@]}; k++)); do
        stop_server "${echo_pids[k]}" "$backend $((k + 1))" "$work/echo.$((k + 1)).log" || ok=1
    done
    echo_pids=()
    if [ -n "$gateway_pid" ]; then
        stop_server "$gateway_pid" GatewayServer "$work/gateway.log" || ok=1
        gateway_pid=""
    fi
    return "$ok"
}

# pid.<c> exists only while client c runs. SIGTERM: a background job of a script ignores SIGINT.
# pid.<c>는 클라이언트 c가 도는 동안에만 있다. SIGTERM을 쓴다: 스크립트의 백그라운드 작업은 SIGINT를 무시한다.
cleanup()
{
    local file
    # a second signal must not cut the cleanup short
    # 두 번째 시그널이 정리를 중간에 끊지 않게 한다
    trap '' INT TERM
    for file in "$work"/pid.*; do
        [ -e "$file" ] || continue
        kill -TERM "$(cat "$file")" 2>/dev/null || true
    done
    stop_servers || true
    wait 2>/dev/null || true
    rm -rf "$work"
}
trap cleanup EXIT
# The traps ignore further signals first: a second one (a process group and its leader can both be signalled) would
# leave the script before it cleaned up.
#
# trap은 먼저 다음 시그널을 무시한다. 두 번째 시그널(프로세스 그룹과 그 리더가 각각 받을 수 있다)은 정리하기 전에
# 스크립트를 끝낼 수 있다.
trap 'trap "" INT TERM; exit 130' INT
trap 'trap "" INT TERM; exit 143' TERM

# key=value from the DummyClient statistics line
# DummyClient 통계 줄의 key=value
field()
{
    echo "$1" | tr ' ' '\n' | awk -F= -v k="$2" '$1 == k { print $2 }'
}

# dropped_batches of the link stats line in a server's log. Fails when the log has none.
# 서버 로그의 link stats 줄에 있는 dropped_batches. 로그에 없으면 실패한다.
dropped_batches()
{
    local value
    value="$(sed -n 's/.*stats wakes=.* dropped_batches=\([0-9]*\).*/\1/p' "$1" | tail -n 1)"
    [ -n "$value" ] || return 1
    echo "$value"
}

# median and minimum of the arguments; the median of none is "-"
# 인자들의 중앙값과 최솟값. 인자가 없으면 중앙값은 "-"
median()
{
    if [ $# -eq 0 ]; then
        echo -
        return
    fi
    printf '%s\n' "$@" | sort -g | awk '{ v[NR] = $1 } END { print v[int((NR + 1) / 2)] }'
}

minimum()
{
    printf '%s\n' "$@" | sort -g | head -n 1
}

add()
{
    awk -v a="$1" -v b="$2" 'BEGIN { printf "%.10g", a + b }'
}

larger()
{
    awk -v a="$1" -v b="$2" 'BEGIN { printf "%.10g", (b > a) ? b : a }'
}

# CPU seconds (user + system) a process has used so far
# 프로세스가 지금까지 쓴 CPU 초(user + system)
cpu_seconds()
{
    awk -v hz="$(getconf CLK_TCK)" '{ sub(/.*\) /, ""); print ($12 + $13) / hz }' "/proc/$1/stat"
}

# the peak resident size of a process in MB
# 프로세스의 최대 상주 크기(MB)
peak_mb()
{
    awk '/^VmHWM:/ { printf "%.1f", $2 / 1024 }' "/proc/$1/status"
}

require_alive()
{
    kill -0 "$1" 2>/dev/null && return 0
    echo "bench_gateway: $2 is not running. Its log:" >&2
    tail -n 30 "$3" >&2
    exit 1
}

start_servers()
{
    local t="$1" max_sessions="$2" k backends=""
    for ((k = 1; k <= echo_servers; k++)); do
        if [ "$mode" = chat ]; then
            printf '{"log":{"level":"info"},"bind_port":%s,"threads":%s,"room":{"max_members":%s}}\n' \
                $((port + 1 + k)) "$backend_threads" "$max_members" > "$work/echo.$k.json"
        else
            printf '{"log":{"level":"info"},"bind_port":%s,"threads":%s,"mode":"%s","group_size":%s%s}\n' \
                $((port + 1 + k)) "$backend_threads" "$([ "$mode" = idle ] && echo echo || echo "$mode")" \
                "$group_size" "${shard_hash:+,\"shard_hash\":\"$shard_hash\"}" > "$work/echo.$k.json"
        fi
        "$bin/$backend" --ip 127.0.0.1 --sid "0.0.11.$k" --config "$work/echo.$k.json" > "$work/echo.$k.log" 2>&1 &
        echo_pids+=($!)
        backends="$backends${backends:+,}{\"sid\":\"0.0.11.$k\",\"endpoint\":\"tcp://127.0.0.1:$((port + 1 + k))\"}"
    done
    printf '{"log":{"level":"%s"},"listen":{"port":%s,"threads":%s,"backlog":%s,"max_sessions":%s},"backends":[%s]}\n' \
        "$gateway_log_level" "$port" "$t" "$backlog" "$max_sessions" "$backends" > "$work/gateway.json"
    "$bin/GatewayServer" --ip 127.0.0.1 --sid 0.0.2.1 --config "$work/gateway.json" > "$work/gateway.log" 2>&1 &
    gateway_pid=$!
    sleep 1
    require_alive "$gateway_pid" GatewayServer "$work/gateway.log"
    for ((k = 1; k <= echo_servers; k++)); do
        require_alive "${echo_pids[k - 1]}" "$backend $k" "$work/echo.$k.log"
    done
}

# With --bind-aliases the clients bind their source address before connecting. A client socket in TIME_WAIT, left by
# an earlier run, then still holds its port on that address for about 60 s. Warns when those ports and the n sessions
# of this run exceed ip_local_port_range on one address. The run goes on.
#
# --bind-aliases가 있으면 클라이언트는 연결하기 전에 원본 주소에 bind한다. 그러면 앞선 실행이 남긴 TIME_WAIT
# 클라이언트 소켓이 약 60초 동안 그 주소의 포트를 계속 쥔다. 그 포트와 이번 실행의 세션 n개가 주소 하나에서
# ip_local_port_range를 넘으면 경고한다. 실행은 계속한다.
warn_time_wait()
{
    local n="$1" a address waiting need used
    [ "$bind_aliases" -gt 1 ] || return 0
    command -v ss > /dev/null || return 0
    need=$(((n + clients - 1) / clients * ((clients + bind_aliases - 1) / bind_aliases)))
    used=$((bind_aliases < clients ? bind_aliases : clients))
    for ((a = 0; a < used; a++)); do
        address="127.0.0.$((2 + a))"
        waiting="$({ ss -Htan state time-wait src "$address" dport = ":$port" 2>/dev/null || true; } | wc -l)"
        if [ $((need + waiting)) -gt "$port_count" ]; then
            echo "bench_gateway: warning: $address has $waiting ports in TIME_WAIT to port $port; with $need new" \
                "sessions that exceeds ip_local_port_range ($port_low-$port_high). Sessions may fail to open:" \
                "wait 60 s between runs or raise --bind-aliases" >&2
        fi
    done
}

# One run of t gateway threads and n sessions. Sets the run_* variables.
# gateway 스레드 t개, 세션 n개의 실행 한 번. run_* 변수를 채운다.
run_once()
{
    local t="$1" n="$2" c k per first=1 jobs=() started ended wall cpu0 cpu_start=() real user sys line
    local client_mode=echo p50s=() sent=0 received=0 delivered=0 counted shards
    local opened_by_client short=()
    [ "$mode" != idle ] || client_mode=idle
    [ "$mode" != chat ] || client_mode=chat
    local rooms_joined=0 room_full=0

    warn_time_wait "$n"
    start_servers "$t" $((n + 100))

    cpu0="$(cpu_seconds "$gateway_pid")"
    for ((k = 0; k < echo_servers; k++)); do
        cpu_start+=("$(cpu_seconds "${echo_pids[k]}")")
    done
    started="$(date +%s.%N)"
    for ((c = 0; c < clients; c++)); do
        # Split n sessions over the processes; each process gets its own range of names.
        # 세션 n개를 프로세스에 나눈다. 프로세스마다 이름 범위가 따로다.
        per=$((n / clients + (c < n % clients ? 1 : 0)))
        local args=(--mode "$client_mode" --ip 127.0.0.1 --port "$port" --session "$per" --duration "$duration"
            --first-index "$first" --interval-ms "$interval" --log-level warn)
        if [ "$mode" != chat ]; then
            args+=(--window "$window" --payload-bytes "$payload")
        elif [ "$rooms" = 0 ]; then
            args+=(--room-size "$room_size")
        else
            args+=(--rooms "$rooms" --chats-per-room "$chats_per_room")
        fi
        if [ "$bind_aliases" -gt 1 ]; then
            args+=(--bind-ip "127.0.0.$((2 + c % bind_aliases))")
        fi
        first=$((first + per))
        (
            set +e
            TIMEFORMAT='%R %U %S'
            # exec keeps the PID written to the file
            # exec하므로 파일에 쓴 PID가 그대로다
            { time bash -c 'echo "$$" > "$1"; shift; exec "$@"' _ "$work/pid.$c" "$bin/DummyClient" "${args[@]}" \
                > "$work/out.$c" 2> "$work/err.$c"; } 2> "$work/time.$c"
        ) &
        jobs+=($!)
        if [ "$c" -lt $((clients - 1)) ]; then
            sleep 0.25
        fi
    done
    # A client exits non-zero when not every session opened; the opened column shows that.
    # 모든 세션이 열리지 않으면 클라이언트는 0이 아닌 코드로 끝난다. opened 열에 나타난다.
    for c in "${jobs[@]}"; do
        wait "$c" || true
    done
    ended="$(date +%s.%N)"
    rm -f "$work"/pid.*
    wall="$(awk -v a="$started" -v b="$ended" 'BEGIN { print b - a }')"

    require_alive "$gateway_pid" GatewayServer "$work/gateway.log"
    run_gateway_cpu="$(awk -v a="$cpu0" -v b="$(cpu_seconds "$gateway_pid")" -v w="$wall" \
        'BEGIN { print (b - a) / w * 100 }')"
    run_gateway_mb="$(peak_mb "$gateway_pid")"
    run_backend_cpu=0
    run_backend_mb=0
    for ((k = 0; k < echo_servers; k++)); do
        require_alive "${echo_pids[k]}" "$backend $((k + 1))" "$work/echo.$((k + 1)).log"
        run_backend_cpu="$(add "$run_backend_cpu" "$(awk -v a="${cpu_start[k]}" \
            -v b="$(cpu_seconds "${echo_pids[k]}")" -v w="$wall" 'BEGIN { print (b - a) / w * 100 }')")"
        run_backend_mb="$(add "$run_backend_mb" "$(peak_mb "${echo_pids[k]}")")"
    done

    run_opened=0
    run_connected=0
    run_p99=-
    run_client_cpu=0
    for ((c = 0; c < clients; c++)); do
        line="$(tail -n 1 "$work/out.$c")"
        # the chat line starts with sessions=, the others with mode=
        # chat의 통계 줄은 sessions=로, 나머지는 mode=로 시작한다
        if [[ "$line" != mode=* && "$line" != sessions=* ]]; then
            echo "bench_gateway: client $c printed no statistics line. Its output:" >&2
            tail -n 10 "$work/out.$c" "$work/err.$c" >&2
            exit 1
        fi
        if [ "$mode" = chat ]; then
            opened_by_client="$(field "$line" logged_in)"
            received=$((received + $(field "$line" chats_received)))
            rooms_joined=$((rooms_joined + $(field "$line" rooms_joined)))
            room_full=$((room_full + $(field "$line" room_full)))
        else
            opened_by_client="$(field "$line" opened)"
            sent=$((sent + $(field "$line" sent)))
            received=$((received + $(field "$line" received)))
        fi
        per=$((n / clients + (c < n % clients ? 1 : 0)))
        [ "$opened_by_client" -ge "$per" ] || short+=("$c $opened_by_client $per")
        run_opened=$((run_opened + opened_by_client))
        run_connected=$((run_connected + $(field "$line" connected)))
        # a client without samples reports 0.000, which is no latency
        # 표본이 없는 클라이언트는 0.000을 쓰는데, 그것은 지연 시간이 아니다
        if [ "$(field "$line" latency_samples)" -gt 0 ]; then
            p50s+=("$(field "$line" latency_p50_ms)")
            if [ "$run_p99" = - ]; then
                run_p99="$(field "$line" latency_p99_ms)"
            else
                run_p99="$(larger "$run_p99" "$(field "$line" latency_p99_ms)")"
            fi
        fi
        read -r real user sys < "$work/time.$c"
        run_client_cpu="$(larger "$run_client_cpu" "$(awk -v r="$real" -v u="$user" -v s="$sys" \
            'BEGIN { print (u + s) / r * 100 }')")"
    done
    run_p50="$(median "${p50s[@]}")"

    # The servers write their record and link counts only when they stop.
    # 서버는 멈출 때에만 레코드 수와 link 수를 쓴다.
    stop_servers || die "a server had to be killed: this run is discarded"

    # A refused link send ends tunnels without counting in dropped_batches; the sessions it closes show here.
    # 거부된 link 송신은 dropped_batches에 세지 않고 터널을 끝낸다. 닫힌 세션은 여기에 나타난다.
    if [ "$run_connected" -lt "$n" ]; then
        echo "bench_gateway: warning: $run_connected of $n sessions were still connected at the end. gateway.log:" >&2
        tail -n 10 "$work/gateway.log" >&2
    fi

    # after the servers stopped, so that their logs are complete
    # 서버가 멈춘 뒤에 쓴다. 그래야 로그가 다 나와 있다
    local entry opened_count wanted
    for entry in ${short[@]+"${short[@]}"}; do
        read -r c opened_count wanted <<< "$entry"
        echo "bench_gateway: warning: client $c opened $opened_count of $wanted sessions. Its output and gateway.log:" >&2
        tail -n 10 "$work/out.$c" "$work/err.$c" "$work/gateway.log" >&2
    done

    run_gateway_dropped=-
    if [ "$gateway_log_level" = info ]; then
        run_gateway_dropped="$(dropped_batches "$work/gateway.log")" || die "GatewayServer logged no dropped_batches"
    fi
    run_backend_dropped=0
    for ((k = 1; k <= echo_servers; k++)); do
        counted="$(dropped_batches "$work/echo.$k.log")" || die "$backend $k logged no dropped_batches"
        run_backend_dropped=$((run_backend_dropped + counted))
    done
    if [ "$run_backend_dropped" != 0 ] || { [ "$run_gateway_dropped" != - ] && [ "$run_gateway_dropped" != 0 ]; }; then
        echo "bench_gateway: warning: dropped_batches gateway=$run_gateway_dropped backend=$run_backend_dropped" >&2
    fi

    if [ "$mode" = chat ]; then
        if [ "$room_full" != 0 ] || [ "$rooms_joined" -lt "$n" ]; then
            echo "bench_gateway: warning: $rooms_joined room joins for $n sessions, $room_full refused as full" >&2
        fi
    fi

    for ((k = 1; k <= echo_servers; k++)); do
        [ "$mode" != chat ] || break
        shards="$(grep -c 'data records received=' "$work/echo.$k.log" || true)"
        [ "$shards" = "$backend_threads" ] || die "EchoServer $k logged $shards of $backend_threads received= lines"
        counted="$(sed -n 's/.*data records received=\([0-9]*\).*/\1/p' "$work/echo.$k.log" |
            awk '{ s += $1 } END { printf "%.0f", s }')"
        delivered=$((delivered + counted))
    done

    # A sink sends nothing back, so its throughput is what the backends counted.
    # sink는 아무것도 돌려보내지 않으므로 처리량은 뒷단이 센 값이다.
    if [ "$mode" = sink ]; then
        run_rate="$(awk -v a="$delivered" -v d="$duration" 'BEGIN { print a / d }')"
    else
        run_rate="$(awk -v a="$received" -v d="$duration" 'BEGIN { print a / d }')"
    fi
    local extra="sent=$sent backend_received=$delivered client_received=$received"
    [ "$mode" != chat ] || extra="rooms_joined=$rooms_joined room_full=$room_full client_received=$received"
    echo "run: threads=$t sessions=$n opened=$run_opened $extra" \
        "dropped_batches=$run_gateway_dropped/$run_backend_dropped" >&2
}

# only the values this run uses
# 이 실행이 쓰는 값만
header="mode=$mode backend_threads=$backend_threads echo_servers=$echo_servers clients=$clients"
case "$mode" in
    chat)
        header="$header interval_ms=$interval"
        if [ "$rooms" = 0 ]; then
            header="$header group_size=$group_size room_size=$room_size"
        else
            header="$header rooms=$rooms chats_per_room=$chats_per_room"
        fi
        ;;
    idle) header="$header shard_hash=${shard_hash:-default}" ;;
    *)
        header="$header window=$window payload_bytes=$payload"
        [ "$window" != 0 ] || header="$header interval_ms=$interval"
        [ "$mode" != multicast ] || header="$header group_size=$group_size"
        header="$header shard_hash=${shard_hash:-default}"
        ;;
esac
echo "$header duration=$duration repeat=$repeat bind_aliases=$bind_aliases gateway_log_level=$gateway_log_level" \
    "backlog=$backlog open_files=$open_files cpus=$(nproc)" >&2

echo "| mode | threads | sessions | msg/s | p50 ms | p99 ms | gateway CPU % | backend CPU % | client CPU % (max)" \
    "| opened | connected | gateway MB | backend MB | gateway dropped_batches | backend dropped_batches |"
echo "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"

for t in $threads; do
    for n in $sessions; do
        rates=() p50=() p99=() gcpu=() bcpu=() ccpu=() opened=() connected=() gmb=() bmb=()
        gdrop=0 bdrop=0
        [ "$gateway_log_level" = info ] || gdrop=-
        for ((r = 0; r < repeat; r++)); do
            run_once "$t" "$n"
            rates+=("$run_rate")
            [ "$run_p50" = - ] || p50+=("$run_p50")
            [ "$run_p99" = - ] || p99+=("$run_p99")
            gcpu+=("$run_gateway_cpu")
            bcpu+=("$run_backend_cpu")
            ccpu+=("$run_client_cpu")
            opened+=("$run_opened")
            connected+=("$run_connected")
            gmb+=("$run_gateway_mb")
            bmb+=("$run_backend_mb")
            [ "$gdrop" = - ] || gdrop=$((gdrop + run_gateway_dropped))
            bdrop=$((bdrop + run_backend_dropped))
        done
        # sink and idle have no round trip to time
        # sink와 idle에는 잴 왕복이 없다
        latency50="-"
        latency99="-"
        if [ "$mode" = echo ] || [ "$mode" = multicast ] || [ "$mode" = chat ]; then
            latency50="$(median "${p50[@]}")"
            latency99="$(median "${p99[@]}")"
        fi
        printf '| %s | %s | %s | %.0f | %s | %s | %.0f | %.0f | %.0f | %s | %s | %.0f | %.0f | %s | %s |\n' \
            "$mode" "$t" "$n" "$(median "${rates[@]}")" "$latency50" "$latency99" "$(median "${gcpu[@]}")" \
            "$(median "${bcpu[@]}")" "$(median "${ccpu[@]}")" "$(minimum "${opened[@]}")" \
            "$(minimum "${connected[@]}")" "$(median "${gmb[@]}")" "$(median "${bmb[@]}")" "$gdrop" "$bdrop"
    done
done

# The clients start 0.25 s apart, so the servers can work longer than the --duration the counts are divided by.
# 클라이언트는 0.25초 간격으로 시작한다. 그래서 서버는 수를 나누는 --duration보다 오래 일할 수 있다.
bias="$(awk -v c="$clients" -v d="$duration" 'BEGIN { printf "%.1f", 25 * (c - 1) / d }')"
drained=""
[ "$mode" != sink ] || drained=" DATA drained after the clients exit is counted too."
if [ "$mode" != idle ]; then
    echo
    echo "msg/s: below the steady rate when the servers keep up; possibly above it by up to about $bias% when a" \
        "server is saturated (0.25*(clients-1)/duration).$drained"
fi
