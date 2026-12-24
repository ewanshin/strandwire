#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <asio.hpp>

#include "DummyClient/client_log.h"
#include "DummyClient/dummy_session.h"
#include "common/server_define.h"

namespace
{

// Returns the value following `name` in argv, or nullptr. Options are all "--name value".
// argv에서 `name` 다음에 오는 값을 반환한다. 없으면 nullptr. 옵션은 모두 "--name value" 형식이다.
const char* option_value(int argc, char* argv[], std::string_view name)
{
    for (int i = 1; i + 1 < argc; ++i)
        if (name == argv[i])
            return argv[i + 1];
    return nullptr;
}

} // namespace

int main(int argc, char* argv[])
{
    std::string ip = "127.0.0.1";
    std::uint16_t port = LISTEN_PORT;
    int sessions = 100;
    int duration_sec = 0;
    int interval_ms = 1000;
    int first_index = 1001;
    int rooms = 10;
    int chats_per_room = 10;

    if (argc < 2)
        std::cout << "Usage: " << argv[0]
                  << " --ip 127.0.0.1 --port 10000 --session 100 --duration 10 [--interval-ms 1000]"
                     " [--rooms 10] [--chats-per-room 10] [--first-index 1001] [--log-level info]"
                     " [--log-dir <folder>]\n";
    if (const char* v = option_value(argc, argv, "--ip"))
        ip = v;
    if (const char* v = option_value(argc, argv, "--port"))
        port = static_cast<std::uint16_t>(std::atoi(v));
    if (const char* v = option_value(argc, argv, "--session"))
        sessions = std::atoi(v);
    if (const char* v = option_value(argc, argv, "--duration"))
        duration_sec = std::atoi(v);
    if (const char* v = option_value(argc, argv, "--interval-ms"))
        interval_ms = std::atoi(v);
    // Several processes against one server need disjoint names: give each its own range.
    // 한 서버에 프로세스 여러 개를 붙이면 이름이 겹치지 않아야 한다. 프로세스마다 다른 범위를 준다.
    if (const char* v = option_value(argc, argv, "--first-index"))
        first_index = std::atoi(v);
    // Each session joins a random room of 1..rooms, sends chats-per-room lines, leaves and picks another.
    // --rooms 0 chats without rooms (the servers under bench/); --chats-per-room 0 never leaves.
    //
    // 세션마다 1..rooms 중 임의의 방에 들어가 chats-per-room줄을 보내고, 나가서 다른 방을 고른다.
    // --rooms 0은 방 없이 채팅한다(bench/의 서버들). --chats-per-room 0은 나가지 않는다.
    if (const char* v = option_value(argc, argv, "--rooms"))
        rooms = std::atoi(v);
    if (const char* v = option_value(argc, argv, "--chats-per-room"))
        chats_per_room = std::atoi(v);
    if (interval_ms < 1)
    {
        std::cerr << "--interval-ms must be >= 1\n";
        return 1;
    }
    if (rooms < 0 || chats_per_room < 0)
    {
        std::cerr << "--rooms and --chats-per-room must be >= 0\n";
        return 1;
    }

    // Logging: console only by default. --log-dir turns the daily file log on.
    // Per-session "LOGIN OK" lines are debug level; use --log-level debug to see them.
    //
    // 로깅: 기본은 콘솔만. --log-dir로 일별 파일 로그를 켠다.
    // 세션별 "LOGIN OK" 줄은 debug 레벨이다. 보려면 --log-level debug를 쓴다.
    nslog::configuration log_conf;
    log_conf.module_name = "DummyClient";
    if (const char* v = option_value(argc, argv, "--log-level"))
        log_conf.log_level = nslog::parse_level(v, log_conf.log_level);
    if (const char* v = option_value(argc, argv, "--log-dir"))
        log_conf.folder_name = v;
    if (!client_log.start(log_conf))
        return 1;

    // One io_context, one thread, N sessions. Sessions are kept in `list` only so their
    // statistics can be read after io.run() returns; the io_context keeps them alive meanwhile.
    //
    // io_context 하나, 스레드 하나, 세션 N개. 세션을 `list`에 두는 이유는 io.run()이 반환한 뒤
    // 통계를 읽기 위해서일 뿐이다. 그동안은 io_context가 세션을 살아 있게 한다.
    asio::io_context io;
    std::vector<std::shared_ptr<dummy_session>> list;
    const auto started = std::chrono::steady_clock::now();
    try
    {
        const asio::ip::tcp::endpoint target(asio::ip::make_address(ip), port);
        for (int i = 0; i < sessions; ++i)
        {
            auto s = std::make_shared<dummy_session>(io, first_index + i, std::chrono::milliseconds(interval_ms), rooms,
                                                     chats_per_room);
            s->start(target);
            list.push_back(std::move(s));
        }

        // --duration N stops the whole run after N seconds; 0 runs until Ctrl+C.
        // --duration N은 N초 후 전체 실행을 멈춘다. 0이면 Ctrl+C까지 실행한다.
        asio::steady_timer stop_timer(io);
        if (duration_sec > 0)
        {
            stop_timer.expires_after(std::chrono::seconds(duration_sec));
            stop_timer.async_wait(
                [&io](const std::error_code& ec)
                {
                    if (!ec)
                        io.stop();
                });
        }
        io.run();
    }
    catch (const std::exception& e)
    {
        client_log.fatal(e.what());
        client_log.stop();
        return 1;
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;

    // flush the log before the statistics line; statics are still alive
    // 통계 줄보다 먼저 로그를 플러시한다. 정적 객체는 아직 살아 있다
    client_log.stop();

    // The statistics line is the program's output (scripts parse it), so it goes to stdout, not the
    // log. Exit code 0 only if every session logged in: a pass/fail signal for scripts.
    //
    // 통계 줄은 프로그램의 출력이므로 (스크립트가 파싱한다) 로그가 아니라 stdout으로 간다.
    // 종료 코드는 모든 세션이 로그인했을 때만 0이다: 스크립트용 합격/불합격 신호.
    std::size_t logged_in = 0;
    std::size_t connected = 0;
    std::size_t chats = 0;
    std::size_t rooms_joined = 0;
    std::size_t room_full = 0;
    std::size_t member_notis = 0;
    std::vector<double> latencies;
    for (const auto& s : list)
    {
        if (s->logged_in())
            ++logged_in;
        if (s->connected())
            ++connected;
        chats += s->chats_received();
        rooms_joined += s->rooms_joined();
        room_full += s->room_full();
        member_notis += s->member_notis();
        latencies.insert(latencies.end(), s->latencies_ms().begin(), s->latencies_ms().end());
    }

    // Throughput is chats_received over the whole run, including the connect and login ramp.
    // Latency percentiles are nearest-rank over all samples; 0 when there are none.
    //
    // 처리량은 연결과 로그인 구간을 포함한 전체 실행 시간 동안의 chats_received이다.
    // 지연 백분위수는 모든 표본에 대한 nearest-rank이며, 표본이 없으면 0이다.
    std::sort(latencies.begin(), latencies.end());
    const auto percentile = [&latencies](double p)
    {
        if (latencies.empty())
            return 0.0;
        const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(latencies.size())));
        return latencies[std::max<std::size_t>(rank, 1) - 1];
    };
    const double throughput = elapsed.count() > 0 ? static_cast<double>(chats) / elapsed.count() : 0.0;

    std::cout << "sessions=" << sessions << " logged_in=" << logged_in << " connected=" << connected
              << " chats_received=" << chats << std::fixed << std::setprecision(1)
              << " throughput_msg_per_s=" << throughput << std::setprecision(3)
              << " latency_p50_ms=" << percentile(0.50) << " latency_p99_ms=" << percentile(0.99)
              << " latency_samples=" << latencies.size() << " rooms_joined=" << rooms_joined
              << " room_full=" << room_full << " member_notis=" << member_notis << '\n';
    return logged_in == static_cast<std::size_t>(sessions) ? 0 : 1;
}
