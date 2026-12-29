// Tests of DummyClient's command line, echo payload (DummyClient/client_options.h) and progress lines (progress.h).
//
// DummyClient의 명령줄, echo 페이로드(DummyClient/client_options.h), 진행 줄(progress.h) 테스트.

#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "DummyClient/client_options.h"
#include "DummyClient/progress.h"
#include "wirecore/testing/test_support.h"

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::cerr << __FILE__ << ":" << __LINE__ << " CHECK failed: " #cond "\n";                                  \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    }                                                                                                                  \
    while (0)

using namespace wirecore;

namespace
{

// Parses the arguments as if they followed the program name.
// 프로그램 이름 뒤에 온 것처럼 인자를 파싱한다.
std::optional<client_options> parse(std::initializer_list<const char*> args, std::string& error)
{
    std::vector<std::string> text{"DummyClient"};
    text.insert(text.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& s : text)
    {
        argv.push_back(s.data());
    }
    error.clear();
    return parse_client_options(static_cast<int>(argv.size()), argv.data(), error);
}

bool rejected(std::initializer_list<const char*> args, const std::string& naming)
{
    std::string error;
    return !parse(args, error) && error.find(naming) != std::string::npos;
}

void payload_round_trip()
{
    const std::vector<char> payload = make_echo_payload(7, 123456789, 32);
    CHECK(payload.size() == 32);
    const auto stamp = read_echo_payload(payload);
    CHECK(stamp.has_value());
    CHECK(stamp->index == 7);
    CHECK(stamp->ns == 123456789);
    CHECK(!read_echo_payload({payload.data(), 11}));
}

void payload_is_big_endian()
{
    const std::vector<char> payload = make_echo_payload(0x01020304, 0x05060708090A0B0C, 14);
    const std::vector<char> expected{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, 0};
    CHECK(payload == expected);
}

void payload_too_small_rejected()
{
    CHECK(rejected({"--mode", "echo", "--payload-bytes", "3"}, "payload-bytes"));
    CHECK(rejected({"--mode", "echo", "--payload-bytes", "11"}, "payload-bytes"));
    CHECK(rejected({"--mode", "echo", "--payload-bytes", "65537"}, "payload-bytes"));
    std::string error;
    CHECK(parse({"--mode", "echo", "--payload-bytes", "12"}, error));
    CHECK(parse({"--mode", "echo", "--payload-bytes", "65536"}, error));
}

void window_zero_needs_interval()
{
    CHECK(rejected({"--mode", "echo", "--window", "0"}, "interval-ms"));
    CHECK(rejected({"--mode", "echo", "--window", "-1"}, "window"));
    CHECK(rejected({"--mode", "echo", "--window", "x"}, "window"));
    std::string error;
    const auto options = parse({"--mode", "echo", "--window", "0", "--interval-ms", "10"}, error);
    CHECK(options);
    CHECK(options->window == 0);
    CHECK(options->interval_ms == 10);
}

void chat_defaults_unchanged()
{
    std::string error;
    const auto options = parse({}, error);
    CHECK(options);
    CHECK(options->mode == client_mode::chat);
    CHECK(options->ip == "127.0.0.1");
    CHECK(options->port == LISTEN_PORT);
    CHECK(options->bind_ip.empty());
    CHECK(options->sessions == 100);
    CHECK(options->duration_sec == 0);
    CHECK(options->interval_ms == 1000);
    CHECK(options->first_index == 1001);
    CHECK(options->rooms == 10);
    CHECK(options->chats_per_room == 10);
    CHECK(options->window == 1);
    CHECK(options->payload_bytes == 32);
}

void modes_and_bind_ip()
{
    std::string error;
    const auto idle = parse({"--mode", "idle", "--bind-ip", "127.0.0.2"}, error);
    CHECK(idle);
    CHECK(idle->mode == client_mode::idle);
    CHECK(idle->bind_ip == "127.0.0.2");
    CHECK(rejected({"--mode", "flood"}, "mode"));
    CHECK(rejected({"--bind-ip", "localhost"}, "bind-ip"));
    CHECK(rejected({"--interval-ms", "0"}, "interval-ms"));
    CHECK(rejected({"--rooms", "-1"}, "rooms"));
}

void test_room_size_option()
{
    std::string error;
    const auto defaults = parse({}, error);
    CHECK(defaults);
    CHECK(defaults->room_size == 0);
    const auto options = parse({"--room-size", "50"}, error);
    CHECK(options);
    CHECK(options->room_size == 50);
    CHECK(rejected({"--room-size", "-1"}, "--room-size"));
    CHECK(rejected({"--room-size", "x"}, "--room-size"));
}

void test_room_of_index()
{
    CHECK(room_of(1001, 1001, 50) == 1);
    CHECK(room_of(1050, 1001, 50) == 1);
    CHECK(room_of(1051, 1001, 50) == 2);
}

void test_report_sec_option()
{
    std::string error;
    const auto defaults = parse({}, error);
    CHECK(defaults);
    CHECK(defaults->report_sec == 5);
    const auto off = parse({"--report-sec", "0"}, error);
    CHECK(off);
    CHECK(off->report_sec == 0);
    CHECK(rejected({"--report-sec", "-1"}, "--report-sec"));
    CHECK(rejected({"--report-sec", "x"}, "--report-sec"));
}

// The second line covers only the time since the first: joins, rates and latency start again.
// 둘째 줄은 첫 줄 이후의 시간만 다룬다. 입장 수, 속도, 지연을 새로 센다.
void test_progress_line_is_about_the_interval()
{
    progress_report report{client_options{}};
    progress_totals t;
    t.sessions = 100;
    t.connected = 100;
    t.in_rooms = 99;
    t.joins = 100;
    t.sent = 450;
    t.received = 4500;
    CHECK(report.line(5.0, t, {3.0, 1.0, 2.0}) ==
          "[   5s] connected 100/100 | in rooms 99 | joins 100 | sent 90/s | received 900/s | p50 2.0 ms p99 3.0 ms");

    t.connected = 63;
    t.lost = 37;
    t.in_rooms = 60;
    t.joins = 145;
    t.sent = 500;
    t.received = 5000;
    CHECK(report.line(10.0, t, {}) ==
          "[  10s] connected 63/100 (37 lost) | in rooms 60 | joins 45 | sent 10/s | received 100/s | p50 - p99 -");
}

void test_progress_line_of_other_modes()
{
    progress_totals t;
    t.sessions = 2;
    t.connected = 2;
    t.sent = 10;
    t.received = 20;

    client_options no_rooms;
    no_rooms.rooms = 0;
    CHECK(progress_report(no_rooms).line(5.0, t, {1.0}) ==
          "[   5s] connected 2/2 | sent 2/s | received 4/s | p50 1.0 ms p99 1.0 ms");
    client_options echo;
    echo.mode = client_mode::echo;
    CHECK(progress_report(echo).line(5.0, t, {1.0}) ==
          "[   5s] connected 2/2 | sent 2/s | received 4/s | p50 1.0 ms p99 1.0 ms");
    client_options idle;
    idle.mode = client_mode::idle;
    CHECK(progress_report(idle).line(5.0, t, {}) == "[   5s] connected 2/2");
}

void test_start_line()
{
    client_options o;
    CHECK(start_line(o) == "start: 100 sessions -> 127.0.0.1:10000, 10 rooms, 10 lines per room, a line every 1000 ms, "
                           "until Ctrl+C");
    o.duration_sec = 10;
    o.chats_per_room = 0;
    CHECK(start_line(o) ==
          "start: 100 sessions -> 127.0.0.1:10000, 10 rooms, never leaving, a line every 1000 ms, for 10 s");
    o.room_size = 50;
    CHECK(start_line(o) == "start: 100 sessions -> 127.0.0.1:10000, fixed rooms of 50, a line every 1000 ms, for 10 s");
    o.mode = client_mode::echo;
    CHECK(start_line(o) == "start: 100 sessions -> 127.0.0.1:10000, echo of 32 bytes, 1 in flight, for 10 s");
    o.mode = client_mode::idle;
    CHECK(start_line(o) == "start: 100 sessions -> 127.0.0.1:10000, idle, for 10 s");
}

void test_percentile()
{
    CHECK(percentile({}, 0.5) == 0.0);
    CHECK(percentile({7.0}, 0.99) == 7.0);
    CHECK(percentile({1.0, 2.0, 3.0, 4.0}, 0.50) == 2.0);
    CHECK(percentile({1.0, 2.0, 3.0, 4.0}, 0.99) == 4.0);
}

} // namespace

int main()
{
    wirecore::testing::init();
    payload_round_trip();
    payload_is_big_endian();
    payload_too_small_rejected();
    window_zero_needs_interval();
    chat_defaults_unchanged();
    modes_and_bind_ip();
    test_room_size_option();
    test_room_of_index();
    test_report_sec_option();
    test_progress_line_is_about_the_interval();
    test_progress_line_of_other_modes();
    test_start_line();
    test_percentile();
    std::cout << "dummy_client_test OK\n";
    return 0;
}
