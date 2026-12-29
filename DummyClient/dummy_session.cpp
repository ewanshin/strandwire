#include "DummyClient/dummy_session.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <iomanip>
#include <optional>
#include <random>
#include <sstream>
#include <system_error>
#include <utility>

#include "DummyClient/client_log.h"
#include "error_code.pb.h"
#include "wirecore/common/error_text.h"
#include "wirecore/lpn/frame_io.h"
#include "wirecore/lpn/msgid.h"
#include "wirecore/lpn/sid.h"
#include "wirecore/lpn/wire.h"

using namespace wirecore;

namespace
{

constexpr auto LOBBY = lpn::tunnel::lobby;
constexpr auto LOBBY_ID = static_cast<std::uint8_t>(lpn::tunnel::lobby);

// 0..interval-1 ms before the first chat line, so N sessions started together do not all chat in
// the same millisecond every interval. thread_local because the generator is not thread-safe.
//
// 첫 채팅 줄 전에 0..interval-1 ms 기다린다. 함께 시작한 세션 N개가 매 주기 같은 밀리초에 모두
// 채팅하지 않게 하기 위해서다. 생성기는 스레드 안전하지 않으므로 thread_local이다.
std::chrono::milliseconds random_delay(std::chrono::milliseconds interval)
{
    thread_local std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<int> dist(0, std::max(0, static_cast<int>(interval.count()) - 1));
    return std::chrono::milliseconds(dist(rng));
}

// 1..rooms, not `previous` when there is a choice
// 1..rooms. 고를 수 있으면 `previous`는 뺀다
int random_room(int rooms, int previous)
{
    thread_local std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<int> dist(1, rooms);
    for (;;)
    {
        const int room = dist(rng);
        if (rooms == 1 || room != previous)
            return room;
    }
}

// The stamp of echo payloads. steady_clock is one clock for every process of a machine.
// echo 페이로드의 시각. steady_clock은 같은 기계의 모든 프로세스에 하나의 시계다.
std::uint64_t now_ns()
{
    const auto since = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(since).count());
}

} // namespace

session_group::session_group(std::size_t sessions, std::string ready_text, std::function<void()> on_all_closed)
    : sessions_(sessions),
      ready_text_(std::move(ready_text)),
      on_all_closed_(std::move(on_all_closed))
{}

void session_group::ready()
{
    if (++ready_ != sessions_)
    {
        return;
    }
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - started_;
    std::ostringstream text;
    text << "all " << sessions_ << " sessions " << ready_text_ << " after " << std::fixed << std::setprecision(1)
         << took.count() << " s";
    client_log.info(text.str());
}

void session_group::closed()
{
    if (++closed_ == sessions_)
    {
        on_all_closed_();
    }
}

void session_group::failure(const std::string& text)
{
    if (++failures_ > MAX_FAILURE_LINES)
    {
        client_log.debug(text);
        return;
    }
    client_log.error(text);
    if (failures_ == MAX_FAILURE_LINES)
    {
        client_log.error("further failures are at debug level");
    }
}

// index becomes the player name "UserName<index>"; main() numbers sessions from --first-index (1001).
// index는 플레이어 이름 "UserName<index>"가 된다. main()은 세션에 --first-index(1001)부터 번호를 매긴다.
dummy_session::dummy_session(asio::io_context& io, int index, const client_options& options, session_group& group)
    : io_(io),
      group_(group),
      socket_(io),
      chat_timer_(io),
      heartbeat_timer_(io),
      reply_timer_(io),
      index_(index),
      interval_(options.interval_ms),
      rooms_(options.rooms),
      chats_per_room_(options.chats_per_room),
      fixed_room_(options.room_size > 0 ? room_of(index, options.first_index, options.room_size) : 0),
      mode_(options.mode),
      window_(options.window),
      payload_bytes_(static_cast<std::size_t>(options.payload_bytes)),
      name_("UserName" + std::to_string(index))
{
    if (!options.bind_ip.empty())
    {
        // the parser already validated it
        // 파서가 이미 검증했다
        bind_address_ = asio::ip::make_address(options.bind_ip);
    }
    lobby_.regist(&dummy_session::on_login_res);
    lobby_.regist(&dummy_session::on_chat_res);
    lobby_.regist(&dummy_session::on_chat_noti);
    lobby_.regist(&dummy_session::on_join_room_res);
    lobby_.regist(&dummy_session::on_leave_room_res);
    lobby_.regist(&dummy_session::on_room_member_noti);
}

void dummy_session::start(asio::ip::tcp::endpoint target)
{
    asio::co_spawn(
        io_,
        [self = shared_from_this(), target]
        {
            return self->run(target);
        },
        asio::detached);
}

// Same flow as NetworkClient: connect -> heartbeat -> CONNECT(LOBBY, anycast) -> read frames.
// All N sessions share one io_context thread, so nothing here needs synchronisation.
//
// NetworkClient와 같은 흐름: 연결 -> 하트비트 -> CONNECT(LOBBY, anycast) -> 프레임 읽기.
// 세션 N개가 io_context 스레드 하나를 공유하므로 여기서는 동기화가 필요 없다.
asio::awaitable<void> dummy_session::run(asio::ip::tcp::endpoint target)
{
    try
    {
        if (bind_address_)
        {
            socket_.open(target.protocol());
            socket_.bind(asio::ip::tcp::endpoint(*bind_address_, 0));
        }
        co_await socket_.async_connect(target, asio::use_awaitable);
        asio::co_spawn(
            io_,
            [self = shared_from_this()]
            {
                return self->heartbeat_loop();
            },
            asio::detached);

        const lpn::sid anycast{0, 0, LOBBY_ID, 0};
        lpn::write_frame(socket_, lpn::make_tunnel(LOBBY, lpn::packet_type::connect, anycast.value()));

        // One read takes the frames that have arrived, up to the reader's 1 KB. Two reads per frame (length, body) made
        // the load generator reach its limit before the servers. on_frame may close the session; the frames after that
        // are dropped.
        //
        // 읽기 한 번이 도착한 프레임들을 가져온다(reader의 1 KB까지). 프레임마다 두 번(길이, 본문) 읽으면 서버보다
        // 부하 발생기가 먼저 한계에 닿았다. on_frame이 세션을 닫을 수 있다. 그 뒤의 프레임은 버린다.
        lpn::frame_reader reader;
        for (;;)
        {
            reader.commit(co_await socket_.async_read_some(reader.prepare(), asio::use_awaitable));
            while (socket_.is_open())
            {
                const std::optional<lpn::frame> f = reader.next();
                if (!f)
                    break;
                on_frame(*f);
            }
        }
    }
    catch (const std::system_error& e)
    {
        if (e.code() != asio::error::operation_aborted)
        {
            group_.failure("[" + name_ + "] disconnected: " + describe(e.code()));
        }
    }
    catch (const std::exception& e)
    {
        group_.failure("[" + name_ + "] error: " + e.what());
    }
    close();
}

// The load itself, started after login succeeds: one chat_req per interval per session, inside a
// room. With N sessions spread over K rooms the server sends about N*N/K chat_noti per interval (see
// chats_received in the statistics). The leave waits one interval after the last line, so that line's
// echo comes back before the session is out of the room.
//
// 부하 그 자체. 로그인 성공 후 시작한다: 방 안에서 세션마다 매 주기 chat_req 하나. 세션 N개가 방 K개에
// 흩어지면 서버는 매 주기 약 N*N/K개의 chat_noti를 보낸다 (통계의 chats_received 참고). 퇴장은 마지막
// 줄 뒤 한 주기를 기다린다. 그래야 그 줄의 되돌림이 방에서 빠지기 전에 돌아온다.
asio::awaitable<void> dummy_session::room_loop()
{
    try
    {
        chat_timer_.expires_after(random_delay(interval_));
        co_await chat_timer_.async_wait(asio::use_awaitable);
        int room = 0;
        const bool uses_rooms = fixed_room_ > 0 || rooms_ > 0;
        while (socket_.is_open())
        {
            // rooms 0 without room_size: no join, for servers that have no rooms
            // room_size 없는 rooms 0: 입장하지 않는다. 방이 없는 서버를 위한 것이다
            if (uses_rooms)
            {
                room = fixed_room_ > 0 ? fixed_room_ : random_room(rooms_, room);
                chat::join_room_req join;
                join.set_room_id(room);
                if (!co_await request(join))
                    break;
            }
            else
            {
                reply_error_ = nserror::SUCCESS;
            }
            if (reply_error_ == nserror::SUCCESS)
            {
                if (uses_rooms)
                {
                    ++rooms_joined_;
                    in_room_ = true;
                }
                // a fixed room, no rooms and chats_per_room 0 never leave
                // 고정 방, 방 없음, chats_per_room 0은 나가지 않는다
                const bool stays = !uses_rooms || fixed_room_ > 0 || chats_per_room_ == 0;
                for (int line = 0; stays || line < chats_per_room_; ++line)
                {
                    chat::chat_req req;
                    const std::uint32_t seq = next_seq_++;
                    req.set_text("TEST CHAT: HELLO~~ This is Player " + std::to_string(index_) + " #" +
                                 std::to_string(seq));
                    // Record the time just before the write: the sample covers the synchronous send too.
                    // 쓰기 직전에 시각을 기록한다: 동기 송신 시간도 표본에 포함된다.
                    pending_[seq] = std::chrono::steady_clock::now();
                    send_message(req);
                    ++chats_sent_;
                    chat_timer_.expires_after(interval_);
                    co_await chat_timer_.async_wait(asio::use_awaitable);
                }
                if (!co_await request(chat::leave_room_req()))
                    break;
                in_room_ = false;
                // lines still unanswered will not be echoed any more
                // 아직 답이 없는 줄은 더 이상 되돌아오지 않는다
                pending_.clear();
            }
            else
            {
                if (reply_error_ == nserror::ROOM_FULL)
                    ++room_full_;
                else
                    client_log.warn("[", name_, "] join room ", room, " failed: ", reply_error_);
                chat_timer_.expires_after(interval_);
                co_await chat_timer_.async_wait(asio::use_awaitable);
            }
        }
    }
    catch (const std::system_error&)
    {
        // timer cancelled by close(), or a write failed: stop chatting
        // close()가 타이머를 취소했거나 쓰기가 실패했다: 채팅을 멈춘다
        close();
    }
}

// One request in flight at a time, so the reply handler knows whom to wake. The reply cannot arrive
// before the wait starts: both run on this one thread and nothing suspends between them.
//
// 한 번에 요청 하나만 진행하므로 응답 핸들러는 누구를 깨울지 안다. 응답은 기다림이 시작되기 전에 올 수
// 없다: 둘 다 이 스레드 하나에서 돌고 그 사이에 멈추는 곳이 없다.
asio::awaitable<bool> dummy_session::request(const google::protobuf::Message& m)
{
    send_message(m);
    reply_timer_.expires_at(asio::steady_timer::time_point::max());
    std::error_code ec;
    co_await reply_timer_.async_wait(asio::redirect_error(asio::use_awaitable, ec));
    co_return socket_.is_open();
}

asio::awaitable<void> dummy_session::heartbeat_loop()
{
    try
    {
        while (socket_.is_open())
        {
            heartbeat_timer_.expires_after(lpn::HEARTBEAT_INTERVAL);
            co_await heartbeat_timer_.async_wait(asio::use_awaitable);
            if (socket_.is_open())
                lpn::write_frame(socket_, lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
        }
    }
    catch (const std::system_error&)
    {
        // timer cancelled or socket closed
        // 타이머가 취소되었거나 소켓이 닫혔다
    }
}

// Synchronous write on the single io thread. A write error throws std::system_error, which the
// calling coroutine (run or room_loop) turns into a close.
//
// 단일 io 스레드에서의 동기 쓰기. 쓰기 오류는 std::system_error를 던지고, 호출한 코루틴(run 또는
// room_loop)이 이를 close로 바꾼다.
void dummy_session::send_message(const google::protobuf::Message& m)
{
    lpn::write_frame(socket_, lpn::make_tunnel(LOBBY, lpn::packet_type::data, lobby_sid_, lpn::encode_message(m)));
}

// Tunnel-level handling; DATA goes to the msgid dispatcher (on_login_res etc.).
// 터널 수준 처리. DATA는 msgid 디스패처로 간다 (on_login_res 등).
void dummy_session::on_frame(const lpn::frame& f)
{
    if (!f.is_tunnel() || f.tunnel_id() != LOBBY_ID)
        return;

    switch (f.type)
    {
    case lpn::packet_type::connect:
    {
        lobby_sid_ = f.server_sid;
        if (mode_ != client_mode::chat)
        {
            on_open();
            break;
        }
        chat::login_req req;
        req.set_name(name_);
        send_message(req);
        break;
    }
    case lpn::packet_type::data:
        if (mode_ == client_mode::chat)
            lobby_.dispatch(*this, f.payload);
        else
            on_payload(f.payload);
        break;
    case lpn::packet_type::shift:
        lobby_sid_ = f.server_sid;
        break;
    case lpn::packet_type::disconnect:
    case lpn::packet_type::failed:
        group_.failure("[" + name_ + "] tunnel closed by server (type " + std::to_string(static_cast<int>(f.type)) +
                       ")");
        close();
        break;
    default:
        break;
    }
}

// The first CONNECT answer starts the load: echo fills its window or starts the open loop; idle sends nothing.
// 첫 CONNECT 답이 부하를 시작한다: echo는 창을 채우거나 open-loop를 시작하고, idle은 아무것도 보내지 않는다.
void dummy_session::on_open()
{
    if (opened_)
    {
        return;
    }
    opened_ = true;
    group_.ready();
    if (mode_ != client_mode::echo)
    {
        return;
    }
    if (window_ == 0)
    {
        asio::co_spawn(
            io_,
            [self = shared_from_this()]
            {
                return self->send_loop();
            },
            asio::detached);
        return;
    }
    for (int i = 0; i < window_; ++i)
    {
        send_payload();
    }
}

// Open loop: one payload every interval whether or not earlier ones came back.
// open-loop: 앞의 것이 돌아왔는지와 상관없이 주기마다 페이로드 하나를 보낸다.
asio::awaitable<void> dummy_session::send_loop()
{
    try
    {
        chat_timer_.expires_after(random_delay(interval_));
        co_await chat_timer_.async_wait(asio::use_awaitable);
        while (socket_.is_open())
        {
            send_payload();
            // From the previous expiry, not from now: wake-up and write time must not lower the offered rate. A late
            // timer fires at once and catches up.
            //
            // 지금이 아니라 앞 만료 시각부터 잰다. 깨어나는 시간과 쓰기 시간이 부하를 낮춰서는 안 된다. 늦은
            // 타이머는 바로 만료되어 따라잡는다.
            chat_timer_.expires_at(chat_timer_.expiry() + interval_);
            co_await chat_timer_.async_wait(asio::use_awaitable);
        }
    }
    catch (const std::system_error&)
    {
        // timer cancelled by close(), or a write failed
        // close()가 타이머를 취소했거나 쓰기가 실패했다
        close();
    }
}

void dummy_session::send_payload()
{
    const std::vector<char> payload = make_echo_payload(static_cast<std::uint32_t>(index_), now_ns(), payload_bytes_);
    lpn::write_frame(socket_, lpn::make_tunnel(LOBBY, lpn::packet_type::data, lobby_sid_, payload));
    ++sent_;
}

// An empty payload is a keep-alive. A multicast server also delivers other sessions' payloads: they are
// counted, but only this session's own give a latency sample and, in closed loop, the next send.
//
// 빈 페이로드는 keep-alive다. multicast 서버는 다른 세션의 페이로드도 보낸다. 그것은 세기만 하고, 지연 표본과
// (closed-loop의) 다음 송신은 이 세션 자신의 페이로드만 만든다.
void dummy_session::on_payload(std::span<const char> payload)
{
    if (payload.empty())
    {
        return;
    }
    ++received_;
    if (mode_ != client_mode::echo)
    {
        return;
    }
    const auto stamp = read_echo_payload(payload);
    if (!stamp || stamp->index != static_cast<std::uint32_t>(index_))
    {
        return;
    }
    latencies_ms_.push_back(static_cast<double>(now_ns() - stamp->ns) / 1e6);
    if (window_ > 0)
    {
        send_payload();
    }
}

void dummy_session::on_login_res(const chat::login_res& res)
{
    if (res.error_code_() != nserror::SUCCESS)
    {
        group_.failure("[" + name_ + "] login failed: " + std::to_string(res.error_code_()));
        close();
        return;
    }
    logged_in_ = true;
    group_.ready();
    // one per session: debug level
    // 세션마다 하나: debug 레벨
    client_log.debug("LOGIN OK: ID[", res.player_id(), "] Name[", name_, "]");
    asio::co_spawn(
        io_,
        [self = shared_from_this()]
        {
            return self->room_loop();
        },
        asio::detached);
}

void dummy_session::on_chat_res(const chat::chat_res& res)
{
    if (res.error_code_() != nserror::SUCCESS)
        client_log.warn("[", name_, "] chat failed: ", res.error_code_());
}

// Every chat line that reaches this session, including its own lines. Summed by main() into the
// chats_received statistic, which is the throughput number of the load test. A line carrying this
// session's own name and a pending "#<seq>" is the echo of its chat_req: that gives a latency sample.
//
// 이 세션에 도달한 모든 채팅 줄, 자기 줄 포함. main()이 chats_received 통계로 합산하며,
// 이것이 부하 테스트의 처리량 수치이다. 이 세션 자신의 이름과 대기 중인 "#<seq>"를 담은 줄은
// 자기 chat_req의 되돌림이며, 이것이 지연 표본이 된다.
void dummy_session::on_chat_noti(const chat::chat_noti& noti)
{
    ++chats_received_;
    if (noti.name() != name_)
        return;
    const std::string& text = noti.text();
    const auto hash = text.rfind('#');
    if (hash == std::string::npos)
        return;
    std::uint32_t seq = 0;
    const auto [end, ec] = std::from_chars(text.data() + hash + 1, text.data() + text.size(), seq);
    if (ec != std::errc{} || end != text.data() + text.size())
        return;
    const auto it = pending_.find(seq);
    if (it == pending_.end())
        return;
    const std::chrono::duration<double, std::milli> rtt = std::chrono::steady_clock::now() - it->second;
    latencies_ms_.push_back(rtt.count());
    pending_.erase(it);
}

void dummy_session::on_join_room_res(const chat::join_room_res& res)
{
    reply_error_ = res.error_code_();
    reply_timer_.cancel();
}

void dummy_session::on_leave_room_res(const chat::leave_room_res& res)
{
    if (res.error_code_() != nserror::SUCCESS)
        client_log.warn("[", name_, "] leave room failed: ", res.error_code_());
    reply_error_ = res.error_code_();
    reply_timer_.cancel();
}

void dummy_session::on_room_member_noti(const chat::room_member_noti&)
{
    ++member_notis_;
}

// Idempotent. Cancelling the timers ends room_loop and heartbeat_loop; closing the socket ends run().
// 멱등이다. 타이머를 취소하면 room_loop와 heartbeat_loop가 끝나고, 소켓을 닫으면 run()이 끝난다.
void dummy_session::close()
{
    std::error_code ec;
    chat_timer_.cancel();
    heartbeat_timer_.cancel();
    reply_timer_.cancel();
    socket_.shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    socket_.close(ec);
    in_room_ = false;
    if (!closed_)
    {
        closed_ = true;
        group_.closed();
    }
}
