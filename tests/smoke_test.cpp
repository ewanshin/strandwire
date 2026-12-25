// End-to-end test: an in-process server, real TCP sockets, the LPN protocol.
// 엔드투엔드 테스트. 프로세스 안의 서버, 실제 TCP 소켓, LPN 프로토콜.

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <asio.hpp>

#include "ServerLib/server.h"
#include "ServerLib/server_log.h"
#include "chat.pb.h"
#include <google/protobuf/stubs/logging.h>
#include "common/lpn/frame.h"
#include "common/lpn/frame_io.h"
#include "common/lpn/msgid.h"
#include "common/lpn/sid.h"
#include "common/lpn/wire.h"
#include "common/os_limits.h"
#include "error_code.pb.h"
#include "tests/test_support.h"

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

using namespace std::chrono_literals;

namespace
{

constexpr auto LOBBY = lpn::tunnel::lobby;
constexpr lpn::sid LOBBY_ANYCAST{0, 0, 11, 0};
constexpr lpn::sid SERVER_SID{0, 0, 11, 1};

struct test_client
{
    asio::ip::tcp::socket socket;
    std::uint64_t lobby_sid = 0;
    std::int32_t player_id = -1;

    explicit test_client(asio::io_context& io)
        : socket(io)
    {}

    asio::awaitable<void> connect(std::uint16_t port)
    {
        co_await socket.async_connect(asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), port),
                                      asio::use_awaitable);
    }

    asio::awaitable<void> send(const lpn::frame& f)
    {
        co_await lpn::async_write_frame(socket, f);
    }
    asio::awaitable<lpn::frame> read()
    {
        co_return co_await lpn::read_frame(socket);
    }

    // CONNECT (anycast) -> CONNECT carrying the server's real sid.
    // CONNECT (anycast) -> 서버의 실제 sid를 담은 CONNECT.
    asio::awaitable<void> open_lobby()
    {
        co_await send(lpn::make_tunnel(LOBBY, lpn::packet_type::connect, LOBBY_ANYCAST.value()));
        const lpn::frame f = co_await read();
        CHECK(f.is_tunnel());
        CHECK(f.tunnel_id() == 11 && f.type == lpn::packet_type::connect);
        CHECK(lpn::sid::from_value(f.server_sid) == SERVER_SID);
        lobby_sid = f.server_sid;
    }

    asio::awaitable<void> send_msg(const google::protobuf::Message& m)
    {
        co_await send(lpn::make_tunnel(LOBBY, lpn::packet_type::data, lobby_sid, lpn::encode_message(m)));
    }

    // Reads one frame and requires it to be DATA on LOBBY carrying message M.
    // 프레임 하나를 읽고 그것이 메시지 M을 담은 LOBBY DATA이기를 요구한다.
    template <class M>
    asio::awaitable<M> expect()
    {
        const lpn::frame f = co_await read();
        CHECK(f.is_tunnel());
        CHECK(f.tunnel_id() == 11 && f.type == lpn::packet_type::data);
        CHECK(f.server_sid == lobby_sid);
        CHECK(f.payload.size() >= lpn::MSGID_SIZE);
        CHECK(lpn::get_u32(f.payload.data()) == lpn::msgid_of<M>());
        M m;
        CHECK(
            m.ParseFromArray(f.payload.data() + lpn::MSGID_SIZE, static_cast<int>(f.payload.size() - lpn::MSGID_SIZE)));
        co_return m;
    }

    asio::awaitable<void> login(const std::string& name)
    {
        chat::login_req req;
        req.set_name(name);
        co_await send_msg(req);
        const auto res = co_await expect<chat::login_res>();
        CHECK(res.error_code_() == nserror::SUCCESS);
        CHECK(res.has_player_id());
        player_id = res.player_id();
    }

    // join_room_req that must succeed; returns the member count
    // 성공해야 하는 join_room_req. 인원을 돌려준다
    asio::awaitable<std::int32_t> join(std::int32_t room_id)
    {
        chat::join_room_req req;
        req.set_room_id(room_id);
        co_await send_msg(req);
        const auto res = co_await expect<chat::join_room_res>();
        CHECK(res.error_code_() == nserror::SUCCESS);
        CHECK(res.room_id() == room_id);
        co_return res.member_count();
    }
};

bool wait_for_count(server& srv, std::size_t expected, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (srv.session_count() == expected)
            return true;
        std::this_thread::sleep_for(10ms);
    }
    return srv.session_count() == expected;
}

asio::awaitable<void> sleep_for(asio::io_context& io, std::chrono::milliseconds d)
{
    asio::steady_timer t(io);
    t.expires_after(d);
    co_await t.async_wait(asio::use_awaitable);
}

// Login, room chat, heartbeat, tunnel errors, unknown message, disconnect bookkeeping.
// 로그인, 방 채팅, 하트비트, 터널 오류, 알 수 없는 메시지, 연결 해제 정리.
void test_main_flow()
{
    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 2;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const std::uint16_t port = srv.port();
    CHECK(port != 0);

    asio::io_context io;
    test_client a(io);
    test_client b(io);
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            co_await a.connect(port);
            co_await b.connect(port);
            CHECK(wait_for_count(srv, 2, 5s));

            // chat before the tunnel is open -> FAILED, connection stays up
            // 터널을 열기 전의 채팅 -> FAILED, 연결은 유지된다
            chat::chat_req early;
            early.set_text("too early");
            co_await a.send(
                lpn::make_tunnel(LOBBY, lpn::packet_type::data, SERVER_SID.value(), lpn::encode_message(early)));
            {
                const lpn::frame f = co_await a.read();
                CHECK(f.type == lpn::packet_type::failed && f.tunnel_id() == 11);
            }

            // a tunnel this server does not serve -> FAILED
            // 이 서버가 서비스하지 않는 터널 -> FAILED
            const lpn::sid region_anycast{0, 0, 13, 0};
            co_await a.send(lpn::make_tunnel(lpn::tunnel::region, lpn::packet_type::connect, region_anycast.value()));
            {
                const lpn::frame f = co_await a.read();
                CHECK(f.type == lpn::packet_type::failed && f.tunnel_id() == 13);
                CHECK(f.server_sid == region_anycast.value());
            }

            co_await a.open_lobby();
            co_await b.open_lobby();

            // chat before login -> chat_res with an error code, no broadcast
            // 로그인 전의 채팅 -> 오류 코드를 담은 chat_res, 브로드캐스트 없음
            co_await a.send_msg(early);
            {
                const auto res = co_await a.expect<chat::chat_res>();
                CHECK(res.error_code_() == nserror::NOT_LOGGED_IN);
            }

            // empty name is rejected
            // 빈 이름은 거부된다
            {
                chat::login_req bad;
                bad.set_name("");
                co_await a.send_msg(bad);
                const auto res = co_await a.expect<chat::login_res>();
                CHECK(res.error_code_() == nserror::INVALID_NAME);
            }

            co_await a.login("alice");
            co_await b.login("bob");
            CHECK(a.player_id != b.player_id);

            // second login on the same session
            // 같은 세션에서의 두 번째 로그인
            {
                chat::login_req again;
                again.set_name("alice2");
                co_await a.send_msg(again);
                const auto res = co_await a.expect<chat::login_res>();
                CHECK(res.error_code_() == nserror::ALREADY_LOGGED_IN);
            }

            // chat outside a room -> NOT_IN_ROOM; then both join room 1, and a is told b joined
            // 방 밖의 채팅 -> NOT_IN_ROOM. 그다음 둘 다 방 1에 들어가고, a는 b가 들어왔다는 알림을 받는다
            co_await a.send_msg(early);
            CHECK((co_await a.expect<chat::chat_res>()).error_code_() == nserror::NOT_IN_ROOM);
            CHECK(co_await a.join(1) == 1);
            CHECK(co_await b.join(1) == 2);
            {
                const auto n = co_await a.expect<chat::room_member_noti>();
                CHECK(n.joined() && n.player_id() == b.player_id && n.name() == "bob");
            }

            // chat: sender gets chat_res then chat_noti, the other client gets chat_noti
            // 채팅: 보낸 쪽은 chat_res 다음 chat_noti를, 다른 클라이언트는 chat_noti를 받는다
            chat::chat_req req;
            req.set_text("hello from alice");
            co_await a.send_msg(req);
            {
                const auto res = co_await a.expect<chat::chat_res>();
                CHECK(res.error_code_() == nserror::SUCCESS);
                const auto na = co_await a.expect<chat::chat_noti>();
                const auto nb = co_await b.expect<chat::chat_noti>();
                CHECK(na.name() == "alice" && na.text() == "hello from alice" && na.player_id() == a.player_id);
                CHECK(nb.name() == "alice" && nb.text() == "hello from alice" && nb.player_id() == a.player_id);
            }

            // Korean text in UTF-8 goes through unchanged
            // UTF-8 한국어 텍스트는 그대로 통과한다
            {
                const std::string korean = "\xEC\x95\x88\xEB\x85\x95"; // "안녕" / UTF-8의 "안녕"
                chat::chat_req kr;
                kr.set_text(korean);
                co_await a.send_msg(kr);
                const auto res = co_await a.expect<chat::chat_res>();
                CHECK(res.error_code_() == nserror::SUCCESS);
                const auto na = co_await a.expect<chat::chat_noti>();
                const auto nb = co_await b.expect<chat::chat_noti>();
                CHECK(na.text() == korean && nb.text() == korean);
            }

            // Text that is not UTF-8 (CP949 bytes from a Korean console) is refused and not broadcast.
            // protobuf logs an error when serializing it here; that is expected.
            //
            // UTF-8이 아닌 텍스트(한국어 콘솔이 보낸 CP949 바이트)는 거부되고 브로드캐스트되지 않는다.
            // 여기서 직렬화할 때 protobuf가 오류를 로그에 남기는데, 그것은 정상이다.
            {
                chat::chat_req cp949;
                cp949.set_text("\xBE\xC8\xB3\xE7"); // "안녕" in CP949 / CP949의 "안녕"
                co_await a.send_msg(cp949);
                const auto res = co_await a.expect<chat::chat_res>();
                CHECK(res.error_code_() == nserror::INVALID_TEXT);
                // b must not have received a chat_noti: its next frame is the heartbeat reply below.
                // b는 chat_noti를 받지 않았어야 한다. b의 다음 프레임은 아래의 하트비트 응답이다.
                co_await b.send(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
                const lpn::frame f = co_await b.read();
                CHECK(f.type == lpn::packet_type::heartbeat);
            }

            // heartbeat
            // 하트비트
            co_await a.send(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
            {
                const lpn::frame f = co_await a.read();
                CHECK(f.type == lpn::packet_type::heartbeat);
                CHECK(f.param == static_cast<std::uint8_t>(lpn::heartbeat_command::noop_res));
            }
            co_await a.send(lpn::make_heartbeat(lpn::heartbeat_command::ping_req));
            {
                const lpn::frame f = co_await a.read();
                CHECK(f.param == static_cast<std::uint8_t>(lpn::heartbeat_command::ping_res));
            }

            // unknown msgid and unknown packet types are dropped; the connection survives
            // 알 수 없는 msgid와 알 수 없는 패킷 타입은 버려진다. 연결은 살아남는다
            {
                std::vector<char> unknown(lpn::MSGID_SIZE);
                lpn::put_u32(unknown.data(), lpn::fnv1a32("chat.no_such_message"));
                co_await a.send(lpn::make_tunnel(LOBBY, lpn::packet_type::data, a.lobby_sid, unknown));

                lpn::frame unknown_type;
                unknown_type.type = static_cast<lpn::packet_type>(0x7F);
                co_await a.send(unknown_type);

                co_await a.send(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
                const lpn::frame f = co_await a.read();
                CHECK(f.type == lpn::packet_type::heartbeat);
            }

            // DISCONNECT closes the tunnel; data afterwards -> FAILED
            // DISCONNECT는 터널을 닫는다. 그 뒤의 데이터 -> FAILED
            co_await b.send(lpn::make_tunnel(LOBBY, lpn::packet_type::disconnect, b.lobby_sid));
            {
                const lpn::frame f = co_await b.read();
                CHECK(f.type == lpn::packet_type::disconnect && f.server_sid == b.lobby_sid);
            }
            co_await b.send_msg(req);
            {
                const lpn::frame f = co_await b.read();
                CHECK(f.type == lpn::packet_type::failed);
            }

            // a malformed frame (tunnel packet too short to hold the server sid) gets the connection dropped
            // 잘못된 프레임(서버 sid를 담기에 너무 짧은 터널 패킷)은 연결을 끊는다
            {
                const char bad[] = {0x00, 0x00, 0x00, 0x04, 0x01, 0x0B, 0x00, 0x00};
                co_await asio::async_write(b.socket, asio::buffer(bad), asio::use_awaitable);
                CHECK(wait_for_count(srv, 1, 5s));
            }

            a.socket.close();
            CHECK(wait_for_count(srv, 0, 5s));
            done = true;
        },
        asio::detached);

    io.run_for(20s);
    CHECK(done);

    srv.stop();
    srv.wait();
    CHECK(srv.session_count() == 0);
}

// Regression: the server closes a session while one of its writes is still in flight.
// Each round makes the server answer (FAILED for data on a closed tunnel) and, without reading
// that answer, immediately sends a malformed frame so that close() races the write completion.
// Before the fix write_loop() popped from a queue that close() had already cleared.
//
// 회귀 테스트: 서버가 쓰기 하나를 아직 보내는 중에 세션을 닫는다.
// 매 라운드마다 서버가 응답하게 만들고(닫힌 터널로 보낸 데이터에 FAILED), 그 응답을 읽지 않은 채
// 곧바로 잘못된 프레임을 보내 close()가 쓰기 완료와 경쟁하게 한다.
// 수정 전에는 write_loop()가 close()가 이미 비운 큐에서 pop했다.
void test_close_during_write()
{
    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 2;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const std::uint16_t port = srv.port();

    asio::io_context io;
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            chat::chat_req req;
            req.set_text("x");
            const std::vector<char> data = lpn::encode(
                lpn::make_tunnel(LOBBY, lpn::packet_type::data, SERVER_SID.value(), lpn::encode_message(req)));
            // CONNECT without a full sid
            // 온전한 sid가 없는 CONNECT
            const char bad[] = {0x00, 0x00, 0x00, 0x04, 0x01, 0x0B, 0x00, 0x00};

            for (int round = 0; round < 100; ++round)
            {
                test_client c(io);
                co_await c.connect(port);

                // Several answers queued, then the malformed frame, all in one write.
                // 응답 여러 개를 쌓아 두고 그 뒤에 잘못된 프레임을, 모두 한 번의 쓰기로 보낸다.
                std::vector<char> burst;
                for (int i = 0; i < 4; ++i)
                    burst.insert(burst.end(), data.begin(), data.end());
                burst.insert(burst.end(), std::begin(bad), std::end(bad));
                co_await asio::async_write(c.socket, asio::buffer(burst), asio::use_awaitable);

                // Drain until the server drops us.
                // 서버가 우리를 끊을 때까지 읽어 비운다.
                try
                {
                    for (;;)
                        co_await c.read();
                }
                catch (const std::system_error&)
                {}
            }
            CHECK(wait_for_count(srv, 0, 5s));
            done = true;
        },
        asio::detached);

    io.run_for(60s);
    CHECK(done);

    srv.stop();
    srv.wait();
}

// An idle connection is dropped after session_timeout; heartbeats keep it alive.
// 유휴 연결은 session_timeout 뒤에 끊긴다. 하트비트가 연결을 살려 둔다.
void test_timeout()
{
    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 1;
    opt.session_timeout = 300ms;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const std::uint16_t port = srv.port();

    asio::io_context io;
    test_client c(io);
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            co_await c.connect(port);
            CHECK(wait_for_count(srv, 1, 5s));

            // Heartbeat every 100 ms for ~700 ms: more than twice the timeout, still connected.
            // 100 ms마다 약 700 ms 동안 하트비트를 보낸다. 타임아웃의 두 배가 넘지만 여전히 연결되어 있다.
            for (int i = 0; i < 7; ++i)
            {
                co_await c.send(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
                const lpn::frame f = co_await c.read();
                CHECK(f.type == lpn::packet_type::heartbeat);
                co_await sleep_for(io, 100ms);
            }
            CHECK(srv.session_count() == 1);

            // Go silent: the server must close the connection.
            // 침묵한다. 서버는 연결을 닫아야 한다.
            bool closed = false;
            try
            {
                co_await c.read();
            }
            catch (const std::system_error&)
            {
                closed = true;
            }
            CHECK(closed);
            CHECK(wait_for_count(srv, 0, 5s));
            done = true;
        },
        asio::detached);

    io.run_for(20s);
    CHECK(done);

    srv.stop();
    srv.wait();
}

// Between init_instance() and start() the port is held: a client can connect and send, but the
// server accepts nothing and reads nothing. start() then accepts the queued connection and
// handles the bytes that waited in the kernel.
//
// init_instance()와 start() 사이에는 포트를 쥐고 있다. 클라이언트는 연결하고 보낼 수 있지만
// 서버는 아무것도 수락하지 않고 아무것도 읽지 않는다. 그 다음 start()가 대기 중인 연결을 수락하고
// 커널에서 기다리던 바이트를 처리한다.
void test_listen_before_start()
{
    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 1;
    server srv(opt);
    srv.init_instance(); // no start() yet / start()는 아직 부르지 않는다
    const std::uint16_t port = srv.port();
    CHECK(port != 0);

    asio::io_context io;
    test_client c(io);
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            // the OS completes the handshake from the backlog
            // OS가 backlog에서 핸드셰이크를 완료한다
            co_await c.connect(port);
            co_await c.send(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
            co_await sleep_for(io, 300ms);
            CHECK(srv.session_count() == 0); // not accepted: no session exists / 수락되지 않았다: 세션이 없다

            srv.start();
            // the queued connection is accepted, the heartbeat answered
            // 대기 중인 연결이 수락되고 하트비트에 응답한다
            const lpn::frame f = co_await c.read();
            CHECK(f.type == lpn::packet_type::heartbeat);
            CHECK(f.param == static_cast<std::uint8_t>(lpn::heartbeat_command::noop_res));
            CHECK(wait_for_count(srv, 1, 5s));
            done = true;
        },
        asio::detached);

    io.run_for(20s);
    CHECK(done);

    srv.stop();
    srv.wait();
}

// A backlog above the OS limit is refused before any port is taken; a backlog equal to the limit
// is fine. Where the OS limit is unknown (Windows) there is nothing to check.
//
// OS 한도보다 큰 backlog는 포트를 잡기 전에 거부된다. 한도와 같은 backlog는 괜찮다. OS 한도를
// 모르는 환경(Windows)에서는 검사할 것이 없다.
void test_backlog_above_os_limit()
{
    const auto limit = os_limits::listen_backlog_limit();
    if (!limit)
        return;

    server_options over;
    over.port = 0;
    over.backlog = *limit + 1;
    over.max_sessions = test_support::TEST_MAX_SESSIONS; // only the backlog is over / backlog만 넘는다
    server refused(over);
    bool threw = false;
    try
    {
        refused.init_instance();
    }
    catch (const std::runtime_error& e)
    {
        threw = true;
        const std::string what = e.what();
        CHECK(what.find("backlog") != std::string::npos);
        CHECK(what.find(std::to_string(*limit)) != std::string::npos);
    }
    CHECK(threw);
    CHECK(refused.port() == 0); // no socket was opened / 소켓을 열지 않았다

    server_options exact;
    exact.port = 0;
    exact.backlog = *limit;
    exact.max_sessions = test_support::TEST_MAX_SESSIONS;
    server accepted(exact);
    accepted.init_instance();
    CHECK(accepted.port() != 0);
}

// A max_sessions the open-files limit cannot hold is refused before any port is taken.
// 열린 파일 수 한도가 담지 못하는 max_sessions는 포트를 잡기 전에 거부된다.
void test_max_sessions_above_file_limit()
{
    const auto files = os_limits::open_files_limit();
    if (!files)
        return;

    server_options over;
    over.port = 0;
    over.backlog = test_support::TEST_BACKLOG;
    over.max_sessions = static_cast<unsigned>(*files); // the 64 reserve does not fit / 여유 64가 들어가지 않는다
    server refused(over);
    bool threw = false;
    try
    {
        refused.init_instance();
    }
    catch (const std::runtime_error& e)
    {
        threw = true;
        const std::string what = e.what();
        CHECK(what.find("max_sessions") != std::string::npos);
        CHECK(what.find("ulimit -n") != std::string::npos);
    }
    CHECK(threw);
    CHECK(refused.port() == 0); // no socket was opened / 소켓을 열지 않았다
}

// Connections above max_sessions are closed right after accept; the ones inside the limit stay.
// max_sessions를 넘는 연결은 accept 직후 닫힌다. 한도 안의 연결은 남는다.
void test_max_sessions_enforced()
{
    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = 2;
    opt.threads = 1;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const asio::ip::tcp::endpoint ep(asio::ip::make_address("127.0.0.1"), srv.port());

    asio::io_context io;
    asio::ip::tcp::socket a(io);
    asio::ip::tcp::socket b(io);
    asio::ip::tcp::socket c(io);
    a.connect(ep);
    b.connect(ep);
    CHECK(wait_for_count(srv, 2, 5s));
    c.connect(ep); // the OS completes the handshake; the server then closes it / OS가 핸드셰이크를 끝내고 서버가 닫는다

    // the third reads end-of-stream (or a reset) instead of staying open
    // 세 번째는 열려 있지 않고 스트림 끝(또는 reset)을 읽는다
    char byte = 0;
    std::error_code ec;
    asio::read(c, asio::buffer(&byte, 1), ec);
    CHECK(ec == asio::error::eof || ec == asio::error::connection_reset);
    CHECK(srv.session_count() == 2);

    srv.stop();
    srv.wait();
}

// A client that stops reading is closed once its send queue would pass MAX_SEND_QUEUE_BYTES. The sender stays
// connected and gets every reply. Large lines and a small receive buffer on the slow client fill the kernel
// buffers and the queue after a few dozen lines.
//
// 읽기를 멈춘 클라이언트는 송신 큐가 MAX_SEND_QUEUE_BYTES를 넘게 되면 닫힌다. 보내는 쪽은 연결을 유지하고 모든
// 응답을 받는다. 큰 줄과 느린 클라이언트의 작은 수신 버퍼 덕분에 커널 버퍼와 큐가 수십 줄 만에 찬다.
void test_send_queue_overflow()
{
    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 1;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const std::uint16_t port = srv.port();

    asio::io_context io;
    test_client slow(io);
    test_client fast(io);
    int sent = 0;
    int acked = 0;
    bool fast_closed = false;
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            slow.socket.open(asio::ip::tcp::v4());
            slow.socket.set_option(asio::socket_base::receive_buffer_size(4096));
            co_await slow.connect(port);
            co_await slow.open_lobby();
            co_await slow.login("slow");
            co_await fast.connect(port);
            co_await fast.open_lobby();
            co_await fast.login("fast");
            co_await slow.join(1);
            co_await fast.join(1);
            CHECK(wait_for_count(srv, 2, 5s));

            // The fast client reads everything and counts the chat_res to its own lines.
            // 빠른 클라이언트는 모든 것을 읽고 자기 줄에 대한 chat_res를 센다.
            asio::co_spawn(
                io,
                [&]() -> asio::awaitable<void>
                {
                    try
                    {
                        for (;;)
                        {
                            const lpn::frame f = co_await fast.read();
                            if (f.is_tunnel() && f.payload.size() >= lpn::MSGID_SIZE &&
                                lpn::get_u32(f.payload.data()) == lpn::msgid_of<chat::chat_res>())
                                ++acked;
                        }
                    }
                    catch (const std::system_error&)
                    {
                        fast_closed = true;
                    }
                },
                asio::detached);

            // At most 8 lines unanswered, so only the slow client falls behind.
            // 답을 받지 못한 줄은 최대 8개다. 그래서 느린 클라이언트만 뒤처진다.
            chat::chat_req req;
            req.set_text(std::string(32 * 1024, 'x'));
            while (srv.session_count() == 2 && sent < 5000)
            {
                co_await fast.send_msg(req);
                ++sent;
                while (sent - acked > 8 && !fast_closed)
                    co_await sleep_for(io, 1ms);
                CHECK(!fast_closed);
            }
            CHECK(wait_for_count(srv, 1, 5s));
            while (acked < sent && !fast_closed)
                co_await sleep_for(io, 1ms);
            CHECK(!fast_closed);
            CHECK(acked == sent);

            // The slow client drains what the kernel still holds, then sees the close.
            // 느린 클라이언트는 커널에 남은 것을 비운 뒤 닫힘을 본다.
            bool slow_closed = false;
            try
            {
                for (;;)
                    co_await slow.read();
            }
            catch (const std::system_error&)
            {
                slow_closed = true;
            }
            CHECK(slow_closed);

            fast.socket.close();
            CHECK(wait_for_count(srv, 0, 5s));
            done = true;
        },
        asio::detached);

    io.run_for(60s);
    CHECK(done);
    std::cout << "send queue overflow after " << sent << " lines of 32 KiB\n";

    srv.stop();
    srv.wait();
}

// Concurrency smoke: clients on a multi-threaded server all chat at once. Every client must receive every
// line of every sender, and each sender's lines in the order they were sent. The load test proper is
// DummyClient; this keeps the cross-shard broadcast path under CTest.
//
// 동시성 스모크: 다중 스레드 서버의 클라이언트들이 한꺼번에 채팅한다. 모든 클라이언트는 모든 송신자의 모든 줄을,
// 송신자마다 보낸 순서대로 받아야 한다. 본격적인 부하 테스트는 DummyClient다. 이 테스트는 샤드를 넘는
// 브로드캐스트 경로를 CTest 안에 둔다.
void test_broadcast_load()
{
    constexpr int CLIENTS = 40;
    constexpr int LINES = 25;

    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 4;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const std::uint16_t port = srv.port();

    asio::io_context io;
    std::vector<std::unique_ptr<test_client>> clients;
    for (int i = 0; i < CLIENTS; ++i)
        clients.push_back(std::make_unique<test_client>(io));
    int ready = 0;
    int finished = 0;

    for (int i = 0; i < CLIENTS; ++i)
    {
        asio::co_spawn(
            io,
            [&, i]() -> asio::awaitable<void>
            {
                test_client& c = *clients[static_cast<std::size_t>(i)];
                co_await c.connect(port);
                co_await c.open_lobby();
                co_await c.login("load" + std::to_string(i));
                co_await c.join(1);
                ++ready;
                while (ready < CLIENTS)
                    co_await sleep_for(io, 5ms);

                asio::co_spawn(
                    io,
                    [&c, i]() -> asio::awaitable<void>
                    {
                        for (int line = 0; line < LINES; ++line)
                        {
                            chat::chat_req req;
                            req.set_text(std::to_string(i) + "#" + std::to_string(line));
                            co_await c.send_msg(req);
                        }
                    },
                    asio::detached);

                // last line number seen from each sender
                // 송신자마다 마지막으로 본 줄 번호
                std::vector<int> last(CLIENTS, -1);
                int received = 0;
                while (received < CLIENTS * LINES)
                {
                    const lpn::frame f = co_await c.read();
                    CHECK(f.is_tunnel() && f.payload.size() >= lpn::MSGID_SIZE);
                    if (lpn::get_u32(f.payload.data()) != lpn::msgid_of<chat::chat_noti>())
                        continue;
                    chat::chat_noti noti;
                    CHECK(noti.ParseFromArray(f.payload.data() + lpn::MSGID_SIZE,
                                              static_cast<int>(f.payload.size() - lpn::MSGID_SIZE)));
                    const std::string& text = noti.text();
                    const auto hash = text.find('#');
                    CHECK(hash != std::string::npos);
                    const int sender = std::stoi(text.substr(0, hash));
                    const int line = std::stoi(text.substr(hash + 1));
                    CHECK(sender >= 0 && sender < CLIENTS);
                    CHECK(noti.name() == "load" + std::to_string(sender));
                    CHECK(line == last[static_cast<std::size_t>(sender)] + 1);
                    last[static_cast<std::size_t>(sender)] = line;
                    ++received;
                }
                ++finished;
            },
            asio::detached);
    }

    io.run_for(60s);
    CHECK(finished == CLIENTS);
    for (auto& c : clients)
        c->socket.close();
    CHECK(wait_for_count(srv, 0, 5s));

    srv.stop();
    srv.wait();
}

// Fuzzing over the network: each connection sends random frames, mostly well-framed with a defined type,
// a tunnel id near the limit and a payload behind a known msgid, sometimes raw noise. The connection may be
// answered or closed; the server must stay up and serve a clean client afterwards. Fixed seed, so a failure
// repeats. protobuf logging is silenced meanwhile (random strings are not UTF-8).
//
// 네트워크를 거친 퍼징: 연결마다 임의 프레임을 보낸다. 대부분은 프레임 경계가 맞고 정의된 type, 한계 근처의
// 터널 id, 알려진 msgid 뒤의 페이로드를 갖는다. 가끔은 날것의 잡음이다. 연결은 응답을 받을 수도 닫힐 수도 있다.
// 서버는 살아 있어야 하고 그 뒤 정상 클라이언트를 처리해야 한다. 시드가 고정이라 실패가 재현된다. 그동안
// protobuf 로그를 끈다(임의 문자열은 UTF-8이 아니다).
void test_fuzz_frames()
{
    google::protobuf::LogHandler* const old_handler = google::protobuf::SetLogHandler(nullptr);

    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 2;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const std::uint16_t port = srv.port();

    std::mt19937 rng(0x5EED17u);
    auto rnd = [&](std::uint32_t n)
    {
        return static_cast<std::uint32_t>(rng() % n);
    };
    const std::uint32_t msgids[] = {lpn::msgid_of<chat::login_req>(),      lpn::msgid_of<chat::chat_req>(),
                                    lpn::msgid_of<chat::chat_noti>(),      lpn::msgid_of<chat::join_room_req>(),
                                    lpn::msgid_of<chat::leave_room_req>(), lpn::msgid_of<chat::room_list_req>()};

    asio::io_context io;
    int answered = 0;
    int closed = 0;
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            for (int round = 0; round < 150; ++round)
            {
                // shared: the timer below may complete after this round has moved on
                // 공유한다: 아래 타이머는 이 라운드가 지나간 뒤에 완료될 수 있다
                const auto c = std::make_shared<test_client>(io);
                co_await c->connect(port);
                std::vector<char> out;
                const std::uint32_t frames = 1 + rnd(12);
                for (std::uint32_t k = 0; k < frames; ++k)
                {
                    if (rnd(10) == 0)
                    {
                        // raw noise, frame_len included
                        // frame_len까지 포함한 날것의 잡음
                        const std::uint32_t n = rnd(32);
                        for (std::uint32_t j = 0; j < n; ++j)
                            out.push_back(static_cast<char>(rnd(256)));
                        continue;
                    }
                    std::vector<char> body;
                    body.push_back(static_cast<char>(rnd(8)));
                    body.push_back(static_cast<char>(rnd(2) ? 11 : rnd(40)));
                    const std::uint32_t sid_bytes = rnd(4) == 0 ? rnd(8) : 8;
                    for (std::uint32_t j = 0; j < sid_bytes; ++j)
                        body.push_back(static_cast<char>(j == 5 ? 11 : rnd(2)));
                    if (rnd(2))
                    {
                        char id[lpn::MSGID_SIZE];
                        lpn::put_u32(id, msgids[rnd(6)]);
                        body.insert(body.end(), id, id + lpn::MSGID_SIZE);
                    }
                    const std::uint32_t n = rnd(24);
                    for (std::uint32_t j = 0; j < n; ++j)
                        body.push_back(static_cast<char>(rnd(256)));
                    char len[lpn::FRAME_LEN_SIZE];
                    lpn::put_u32(len, static_cast<std::uint32_t>(body.size()));
                    out.insert(out.end(), len, len + lpn::FRAME_LEN_SIZE);
                    out.insert(out.end(), body.begin(), body.end());
                }
                // A heartbeat last: its reply means the connection survived everything before it.
                // 마지막에 하트비트: 그 응답은 연결이 앞의 모든 것을 견뎠다는 뜻이다.
                const std::vector<char> hb = lpn::encode(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
                out.insert(out.end(), hb.begin(), hb.end());

                bool got_reply = false;
                try
                {
                    co_await asio::async_write(c->socket, asio::buffer(out), asio::use_awaitable);
                    // Noise may leave the server waiting for the rest of a frame: give up after a while.
                    // 잡음 때문에 서버가 프레임의 나머지를 기다릴 수 있다. 잠시 뒤 포기한다.
                    asio::steady_timer limit(io);
                    limit.expires_after(500ms);
                    limit.async_wait(
                        [c](const std::error_code& ec)
                        {
                            if (!ec)
                                c->socket.close();
                        });
                    for (;;)
                    {
                        const lpn::frame f = co_await c->read();
                        if (f.type == lpn::packet_type::heartbeat &&
                            f.param == static_cast<std::uint8_t>(lpn::heartbeat_command::noop_res))
                        {
                            got_reply = true;
                            break;
                        }
                    }
                    limit.cancel();
                }
                catch (const std::system_error&)
                {}
                // Close now: the cancelled timer handler keeps c alive until it runs, and wait_for_count below
                // blocks this thread.
                //
                // 지금 닫는다: 취소된 타이머 핸들러는 실행될 때까지 c를 살려 두고,
                // 아래 wait_for_count는 이 스레드를 막는다.
                std::error_code ignored;
                c->socket.close(ignored);
                got_reply ? ++answered : ++closed;
            }
            CHECK(wait_for_count(srv, 0, 5s));

            // The server still serves a clean client.
            // 서버는 여전히 정상 클라이언트를 처리한다.
            test_client c(io);
            co_await c.connect(port);
            co_await c.open_lobby();
            co_await c.login("after-fuzz");
            CHECK(co_await c.join(1) == 1);
            chat::chat_req req;
            req.set_text("still here");
            co_await c.send_msg(req);
            CHECK((co_await c.expect<chat::chat_res>()).error_code_() == nserror::SUCCESS);
            CHECK((co_await c.expect<chat::chat_noti>()).text() == "still here");
            done = true;
        },
        asio::detached);

    io.run_for(60s);
    CHECK(done);
    CHECK(answered > 0 && closed > 0);
    std::cout << "fuzz: " << answered << " connections answered, " << closed << " closed\n";

    srv.stop();
    srv.wait();
    google::protobuf::SetLogHandler(old_handler);
}

// Rooms on a 4-thread server with a cap of 3: every error code, the cap, chat scoped to the room, member
// notices, the room list, and the three ways out (leave_room_req, closing the connection, closing the LOBBY
// tunnel). Rooms 7 and 8 have different owner shards.
//
// 상한이 3인 4스레드 서버의 방: 모든 오류 코드, 상한, 방 범위의 채팅, 멤버 알림, 방 목록, 그리고 나가는
// 세 방법(leave_room_req, 연결 끊기, LOBBY 터널 닫기). 방 7과 8은 맡은 샤드가 다르다.
void test_rooms()
{
    server_options opt;
    opt.port = 0;
    opt.backlog = test_support::TEST_BACKLOG;
    opt.max_sessions = test_support::TEST_MAX_SESSIONS;
    opt.threads = 4;
    opt.max_room_members = 3;
    server srv(opt);
    srv.init_instance();
    srv.start();
    const std::uint16_t port = srv.port();

    asio::io_context io;
    test_client a(io);
    test_client b(io);
    test_client c(io);
    test_client d(io);
    test_client e(io);
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            const auto join_error = [](test_client& t, std::int32_t room_id) -> asio::awaitable<std::int32_t>
            {
                chat::join_room_req req;
                req.set_room_id(room_id);
                co_await t.send_msg(req);
                co_return (co_await t.expect<chat::join_room_res>()).error_code_();
            };
            const auto leave = [](test_client& t) -> asio::awaitable<std::int32_t>
            {
                co_await t.send_msg(chat::leave_room_req());
                co_return (co_await t.expect<chat::leave_room_res>()).error_code_();
            };
            const auto chat_line = [](test_client& t, const std::string& text) -> asio::awaitable<std::int32_t>
            {
                chat::chat_req req;
                req.set_text(text);
                co_await t.send_msg(req);
                co_return (co_await t.expect<chat::chat_res>()).error_code_();
            };
            // the room list as "id:count id:count"
            // 방 목록을 "id:인원 id:인원"으로
            const auto rooms = [](test_client& t) -> asio::awaitable<std::string>
            {
                co_await t.send_msg(chat::room_list_req());
                const auto res = co_await t.expect<chat::room_list_res>();
                CHECK(res.error_code_() == nserror::SUCCESS);
                CHECK(res.max_members() == 3);
                std::string out;
                for (const chat::room_info& r : res.rooms())
                    out +=
                        (out.empty() ? "" : " ") + std::to_string(r.room_id()) + ":" + std::to_string(r.member_count());
                co_return out;
            };
            const auto member = [](test_client& t, const test_client& who, bool joined) -> asio::awaitable<void>
            {
                const auto n = co_await t.expect<chat::room_member_noti>();
                CHECK(n.player_id() == who.player_id && n.joined() == joined);
            };
            // nothing is waiting for t: its next frame is the heartbeat reply
            // t에게 기다리는 것이 없다. t의 다음 프레임은 하트비트 응답이다
            const auto nothing_for = [](test_client& t) -> asio::awaitable<void>
            {
                co_await t.send(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
                CHECK((co_await t.read()).type == lpn::packet_type::heartbeat);
            };

            for (test_client* t : {&a, &b, &c, &d, &e})
            {
                co_await t->connect(port);
                co_await t->open_lobby();
            }
            CHECK(co_await join_error(a, 7) == nserror::NOT_LOGGED_IN);
            CHECK(co_await leave(a) == nserror::NOT_LOGGED_IN);
            co_await a.send_msg(chat::room_list_req());
            CHECK((co_await a.expect<chat::room_list_res>()).error_code_() == nserror::NOT_LOGGED_IN);
            co_await a.login("a");
            co_await b.login("b");
            co_await c.login("c");
            co_await d.login("d");
            co_await e.login("e");

            CHECK(co_await join_error(a, 0) == nserror::INVALID_ROOM);
            CHECK(co_await join_error(a, -5) == nserror::INVALID_ROOM);
            CHECK(co_await leave(a) == nserror::NOT_IN_ROOM);
            CHECK(co_await chat_line(a, "nobody") == nserror::NOT_IN_ROOM);
            CHECK(co_await rooms(a) == "");

            CHECK(co_await a.join(7) == 1);
            CHECK(co_await join_error(a, 8) == nserror::ALREADY_IN_ROOM);
            CHECK(co_await b.join(7) == 2);
            co_await member(a, b, true);
            CHECK(co_await c.join(7) == 3);
            co_await member(a, c, true);
            co_await member(b, c, true);
            CHECK(co_await join_error(d, 7) == nserror::ROOM_FULL);
            CHECK(co_await d.join(8) == 1);
            CHECK(co_await e.join(8) == 2);
            co_await member(d, e, true);

            // chat reaches the sender's room only
            // 채팅은 보낸 쪽의 방에만 닿는다
            CHECK(co_await chat_line(a, "in 7") == nserror::SUCCESS);
            for (test_client* t : {&a, &b, &c})
            {
                const auto n = co_await t->expect<chat::chat_noti>();
                CHECK(n.text() == "in 7" && n.player_id() == a.player_id);
            }
            CHECK(co_await chat_line(e, "in 8") == nserror::SUCCESS);
            for (test_client* t : {&d, &e})
                CHECK((co_await t->expect<chat::chat_noti>()).text() == "in 8");
            for (test_client* t : {&a, &b, &c, &d, &e})
                co_await nothing_for(*t);

            // the list gathers both owner shards, in room id order, from inside a room or not
            // 목록은 두 맡은 샤드를 모아 방 id 순서로 온다. 방 안에서든 밖에서든
            CHECK(co_await rooms(e) == "7:3 8:2");

            // leave_room_req: the others are told, and chat no longer reaches the leaver
            // leave_room_req: 다른 멤버가 알림을 받고, 나간 쪽에는 채팅이 더 닿지 않는다
            CHECK(co_await leave(b) == nserror::SUCCESS);
            co_await member(a, b, false);
            co_await member(c, b, false);
            CHECK(co_await chat_line(b, "gone") == nserror::NOT_IN_ROOM);
            CHECK(co_await chat_line(c, "after b") == nserror::SUCCESS);
            CHECK((co_await a.expect<chat::chat_noti>()).text() == "after b");
            CHECK((co_await c.expect<chat::chat_noti>()).text() == "after b");
            co_await nothing_for(b);

            // a closed connection leaves its room, which frees its place
            // 끊긴 연결은 방에서 나가고, 그 자리가 빈다
            CHECK(co_await b.join(7) == 3);
            co_await member(a, b, true);
            co_await member(c, b, true);
            c.socket.close();
            co_await member(a, c, false);
            co_await member(b, c, false);
            CHECK(co_await leave(d) == nserror::SUCCESS);
            co_await member(e, d, false);
            CHECK(co_await d.join(7) == 3);
            co_await member(a, d, true);
            co_await member(b, d, true);

            // the last member out removes the room; the next join creates it again
            // 마지막 멤버가 나가면 방이 없어지고, 다음 입장이 다시 만든다
            CHECK(co_await leave(e) == nserror::SUCCESS);
            CHECK(co_await rooms(e) == "7:3");
            CHECK(co_await e.join(8) == 1);

            // closing the LOBBY tunnel leaves the room too
            // LOBBY 터널을 닫아도 방에서 나간다
            co_await a.send(lpn::make_tunnel(LOBBY, lpn::packet_type::disconnect, a.lobby_sid));
            CHECK((co_await a.read()).type == lpn::packet_type::disconnect);
            co_await member(b, a, false);
            co_await member(d, a, false);

            for (test_client* t : {&a, &b, &d, &e})
                t->socket.close();
            CHECK(wait_for_count(srv, 0, 5s));
            done = true;
        },
        asio::detached);

    io.run_for(30s);
    CHECK(done);

    srv.stop();
    srv.wait();
}

} // namespace

int main()
{
    test_support::init();

    // Server log on the console only, so a failing run shows what the server saw.
    // 서버 로그는 콘솔에만 남겨, 실패한 실행에서 서버가 본 것이 보이게 한다.
    nslog::configuration log_conf;
    log_conf.module_name = "smoke_test";
    server_log.start(log_conf);

    test_main_flow();
    test_rooms();
    test_close_during_write();
    test_timeout();
    test_listen_before_start();
    test_backlog_above_os_limit();
    test_max_sessions_above_file_limit();
    test_max_sessions_enforced();
    test_send_queue_overflow();
    test_broadcast_load();
    test_fuzz_frames();

    server_log.stop();
    std::cout << "smoke_test: OK\n";
    return 0;
}
