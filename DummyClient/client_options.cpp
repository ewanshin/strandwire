#include "DummyClient/client_options.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <system_error>

#include <asio.hpp>

#include "wirecore/lpn/wire.h"

using namespace wirecore;

namespace
{

constexpr int MIN_PAYLOAD_BYTES = static_cast<int>(ECHO_STAMP_SIZE);
constexpr int MAX_PAYLOAD_BYTES = 65536;

// Returns the value following `name` in argv, or nullptr.
// argv에서 `name` 다음에 오는 값을 반환한다. 없으면 nullptr.
const char* option_value(int argc, char* argv[], std::string_view name)
{
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (name == argv[i])
        {
            return argv[i + 1];
        }
    }
    return nullptr;
}

// The whole text must be a number.
// 문자열 전체가 숫자여야 한다.
bool to_int(const char* text, int& out)
{
    const char* end = text + std::strlen(text);
    const auto [ptr, ec] = std::from_chars(text, end, out);
    return ec == std::errc{} && ptr == end;
}

void read_int(int argc, char* argv[], std::string_view name, int& out)
{
    if (const char* v = option_value(argc, argv, name))
    {
        out = std::atoi(v);
    }
}

} // namespace

std::optional<client_options> parse_client_options(int argc, char* argv[], std::string& error)
{
    client_options o;
    const auto fail = [&error](std::string text) -> std::optional<client_options>
    {
        error = std::move(text);
        return std::nullopt;
    };

    if (const char* v = option_value(argc, argv, "--mode"))
    {
        const std::string_view mode = v;
        if (mode == "chat")
        {
            o.mode = client_mode::chat;
        }
        else if (mode == "echo")
        {
            o.mode = client_mode::echo;
        }
        else if (mode == "idle")
        {
            o.mode = client_mode::idle;
        }
        else
        {
            return fail("--mode must be chat, echo or idle");
        }
    }
    if (const char* v = option_value(argc, argv, "--ip"))
    {
        o.ip = v;
    }
    if (const char* v = option_value(argc, argv, "--port"))
    {
        o.port = static_cast<std::uint16_t>(std::atoi(v));
    }
    if (const char* v = option_value(argc, argv, "--bind-ip"))
    {
        std::error_code ec;
        asio::ip::make_address(v, ec);
        if (ec)
        {
            return fail("--bind-ip is not an IP address: " + std::string(v));
        }
        o.bind_ip = v;
    }
    read_int(argc, argv, "--session", o.sessions);
    read_int(argc, argv, "--duration", o.duration_sec);
    read_int(argc, argv, "--interval-ms", o.interval_ms);
    // Several processes against one server need disjoint names: give each its own range.
    // 한 서버에 프로세스 여러 개를 붙이면 이름이 겹치지 않아야 한다. 프로세스마다 다른 범위를 준다.
    read_int(argc, argv, "--first-index", o.first_index);
    // Each session joins a random room of 1..rooms, sends chats-per-room lines, leaves and picks another.
    // --rooms 0 chats without rooms (for servers that have no rooms); --chats-per-room 0 never leaves.
    //
    // 세션마다 1..rooms 중 임의의 방에 들어가 chats-per-room줄을 보내고, 나가서 다른 방을 고른다.
    // --rooms 0은 방 없이 채팅한다(방이 없는 서버용). --chats-per-room 0은 나가지 않는다.
    read_int(argc, argv, "--rooms", o.rooms);
    read_int(argc, argv, "--chats-per-room", o.chats_per_room);
    // --room-size N puts every N sessions into one room for the whole run.
    // --room-size N은 세션 N개씩을 실행 내내 같은 방에 둔다.
    if (const char* v = option_value(argc, argv, "--room-size"))
    {
        if (!to_int(v, o.room_size) || o.room_size < 0)
        {
            return fail("--room-size must be >= 0");
        }
    }
    if (const char* v = option_value(argc, argv, "--report-sec"))
    {
        if (!to_int(v, o.report_sec) || o.report_sec < 0)
        {
            return fail("--report-sec must be >= 0");
        }
    }
    if (const char* v = option_value(argc, argv, "--log-level"))
    {
        o.log_level = v;
    }
    if (const char* v = option_value(argc, argv, "--log-dir"))
    {
        o.log_dir = v;
    }
    if (o.interval_ms < 1)
    {
        return fail("--interval-ms must be >= 1");
    }
    if (o.rooms < 0 || o.chats_per_room < 0)
    {
        return fail("--rooms and --chats-per-room must be >= 0");
    }

    if (o.mode == client_mode::echo)
    {
        if (const char* v = option_value(argc, argv, "--window"))
        {
            if (!to_int(v, o.window) || o.window < 0)
            {
                return fail("--window must be >= 0");
            }
        }
        if (o.window == 0 && option_value(argc, argv, "--interval-ms") == nullptr)
        {
            return fail("--window 0 (open loop) needs --interval-ms");
        }
        if (const char* v = option_value(argc, argv, "--payload-bytes"))
        {
            if (!to_int(v, o.payload_bytes) || o.payload_bytes < MIN_PAYLOAD_BYTES ||
                o.payload_bytes > MAX_PAYLOAD_BYTES)
            {
                return fail("--payload-bytes must be " + std::to_string(MIN_PAYLOAD_BYTES) + ".." +
                            std::to_string(MAX_PAYLOAD_BYTES));
            }
        }
    }
    return o;
}

int room_of(int index, int first_index, int room_size)
{
    return (index - first_index) / room_size + 1;
}

std::vector<char> make_echo_payload(std::uint32_t index, std::uint64_t ns, std::size_t bytes)
{
    std::vector<char> out(std::max(bytes, ECHO_STAMP_SIZE), 0);
    lpn::put_u32(out.data(), index);
    lpn::put_u64(out.data() + sizeof(index), ns);
    return out;
}

std::optional<echo_stamp> read_echo_payload(std::span<const char> payload)
{
    if (payload.size() < ECHO_STAMP_SIZE)
    {
        return std::nullopt;
    }
    echo_stamp stamp;
    stamp.index = lpn::get_u32(payload.data());
    stamp.ns = lpn::get_u64(payload.data() + sizeof(stamp.index));
    return stamp;
}
