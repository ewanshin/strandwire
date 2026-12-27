#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <asio.hpp>

#include "DummyClient/client_log.h"
#include "DummyClient/client_options.h"
#include "DummyClient/dummy_session.h"

using namespace wirecore;

namespace
{

void print_usage(std::ostream& out, const char* program)
{
    out << "Usage: " << program
        << " --ip 127.0.0.1 --port 10000 --session 100 --duration 10 [--mode chat|echo|idle]"
           " [--interval-ms 1000] [--rooms 10] [--chats-per-room 10] [--room-size 0] [--window 1] [--payload-bytes 32]"
           " [--first-index 1001] [--bind-ip <address>] [--log-level info] [--log-dir <folder>]\n";
}

// Nearest-rank percentile of sorted samples; 0 when there are none.
// 정렬한 표본의 nearest-rank 백분위수. 표본이 없으면 0.
double percentile(const std::vector<double>& sorted, double p)
{
    if (sorted.empty())
    {
        return 0.0;
    }
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(sorted.size())));
    return sorted[std::max<std::size_t>(rank, 1) - 1];
}

// The statistics line of chat mode. Returns the exit code: 0 only if every session logged in.
// chat 모드의 통계 줄. 종료 코드를 반환한다: 모든 세션이 로그인했을 때만 0.
int report_chat(const client_options& options, const std::vector<std::shared_ptr<dummy_session>>& list, double elapsed)
{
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
    // 처리량은 연결과 로그인 구간을 포함한 전체 실행 시간 동안의 chats_received이다.
    std::sort(latencies.begin(), latencies.end());
    const double throughput = elapsed > 0 ? static_cast<double>(chats) / elapsed : 0.0;

    std::cout << "sessions=" << options.sessions << " logged_in=" << logged_in << " connected=" << connected
              << " chats_received=" << chats << std::fixed << std::setprecision(1)
              << " throughput_msg_per_s=" << throughput << std::setprecision(3)
              << " latency_p50_ms=" << percentile(latencies, 0.50) << " latency_p99_ms=" << percentile(latencies, 0.99)
              << " latency_samples=" << latencies.size() << " rooms_joined=" << rooms_joined
              << " room_full=" << room_full << " member_notis=" << member_notis << '\n';
    return logged_in == static_cast<std::size_t>(options.sessions) ? 0 : 1;
}

// The statistics line of echo and idle mode. Returns the exit code: 0 only if every session opened its tunnel.
// echo와 idle 모드의 통계 줄. 종료 코드를 반환한다: 모든 세션이 터널을 열었을 때만 0.
int report_tunnel(const client_options& options, const std::vector<std::shared_ptr<dummy_session>>& list,
                  double elapsed)
{
    std::size_t opened = 0;
    std::size_t connected = 0;
    std::size_t sent = 0;
    std::size_t received = 0;
    std::vector<double> latencies;
    for (const auto& s : list)
    {
        if (s->opened())
        {
            ++opened;
        }
        if (s->connected())
        {
            ++connected;
        }
        sent += s->sent();
        received += s->received();
        latencies.insert(latencies.end(), s->latencies_ms().begin(), s->latencies_ms().end());
    }

    // Throughput is received over the whole run. Each own message received is one latency sample.
    // 처리량은 전체 실행 시간 동안의 received이다. 받은 자기 메시지 하나가 지연 표본 하나다.
    std::sort(latencies.begin(), latencies.end());
    const double throughput = elapsed > 0 ? static_cast<double>(received) / elapsed : 0.0;

    std::cout << "mode=" << (options.mode == client_mode::echo ? "echo" : "idle") << " sessions=" << options.sessions
              << " opened=" << opened << " connected=" << connected << " sent=" << sent << " received=" << received
              << " own_received=" << latencies.size() << std::fixed << std::setprecision(1)
              << " throughput_msg_per_s=" << throughput << std::setprecision(3)
              << " latency_p50_ms=" << percentile(latencies, 0.50) << " latency_p99_ms=" << percentile(latencies, 0.99)
              << " latency_samples=" << latencies.size() << '\n';
    return opened == static_cast<std::size_t>(options.sessions) ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc < 2)
        print_usage(std::cout, argv[0]);
    std::string error;
    const auto options = parse_client_options(argc, argv, error);
    if (!options)
    {
        std::cerr << error << '\n';
        print_usage(std::cerr, argv[0]);
        return 1;
    }

    // Logging: console only by default. --log-dir turns the daily file log on.
    // Per-session "LOGIN OK" lines are debug level; use --log-level debug to see them.
    //
    // 로깅: 기본은 콘솔만. --log-dir로 일별 파일 로그를 켠다.
    // 세션별 "LOGIN OK" 줄은 debug 레벨이다. 보려면 --log-level debug를 쓴다.
    logging::configuration log_conf;
    log_conf.module_name = "DummyClient";
    if (!options->log_level.empty())
        log_conf.log_level = logging::parse_level(options->log_level, log_conf.log_level);
    if (!options->log_dir.empty())
        log_conf.folder_name = options->log_dir;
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
        const asio::ip::tcp::endpoint target(asio::ip::make_address(options->ip), options->port);
        for (int i = 0; i < options->sessions; ++i)
        {
            auto s = std::make_shared<dummy_session>(io, options->first_index + i, *options);
            s->start(target);
            list.push_back(std::move(s));
        }

        // --duration N stops the whole run after N seconds; 0 runs until Ctrl+C.
        // --duration N은 N초 후 전체 실행을 멈춘다. 0이면 Ctrl+C까지 실행한다.
        asio::steady_timer stop_timer(io);
        if (options->duration_sec > 0)
        {
            stop_timer.expires_after(std::chrono::seconds(options->duration_sec));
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
    // log. The exit code is a pass/fail signal for scripts.
    //
    // 통계 줄은 프로그램의 출력이므로 (스크립트가 파싱한다) 로그가 아니라 stdout으로 간다.
    // 종료 코드는 스크립트용 합격/불합격 신호다.
    if (options->mode == client_mode::chat)
        return report_chat(*options, list, elapsed.count());
    return report_tunnel(*options, list, elapsed.count());
}
