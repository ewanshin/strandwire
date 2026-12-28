// Tests of gateway + ChatServer's backend under load and abuse, in process (tests/chat_host.h) over real TCP sockets:
// a client that does not read, everyone chatting at once, closing during a write, random frames, and the start-up
// checks and limits. The functional tests are chat_test and contract_gateway_test.
// `load_test --verbose` prints the server log at debug level; without it the log is off.
//
// gateway + ChatServer의 뒷단을 한 프로세스에 두고(tests/chat_host.h) 실제 TCP 소켓으로 부하와 잘못된 사용을 시험한다:
// 읽지 않는 클라이언트, 모두가 한꺼번에 하는 채팅, 쓰는 중에 닫기, 임의 프레임, 시작할 때의 검사와 한도. 기능 테스트는
// chat_test와 contract_gateway_test다.
// `load_test --verbose`는 서버 로그를 debug 수준으로 찍는다. 없으면 로그는 꺼진다.

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <asio.hpp>
#include <google/protobuf/stubs/logging.h>

#include "chat.pb.h"
#include "error_code.pb.h"
#include "tests/chat_host.h"
#include "tests/lobby_client.h"
#include "wirecore/common/os_limits.h"
#include "wirecore/gateway/gateway_server.h"
#include "wirecore/gateway/gateway_shard.h"
#include "wirecore/lpn/frame.h"
#include "wirecore/lpn/frame_io.h"
#include "wirecore/lpn/msgid.h"
#include "wirecore/lpn/sid.h"
#include "wirecore/lpn/wire.h"
#include "wirecore/testing/test_support.h"

#define CHECK(cond) LOBBY_CHECK(cond)

using namespace lobby_test;
namespace lpn = wirecore::lpn;

namespace
{

constexpr lpn::sid LOBBY_ANYCAST{0, 0, 11, 0};
constexpr lpn::sid BACKEND_SID{0, 0, 11, 1};
// a tunnel no backend serves here
// 여기서는 어떤 뒷단도 맡지 않는 터널
constexpr std::uint8_t REGION = static_cast<std::uint8_t>(lpn::tunnel::region);

bool verbose_log = false;

chat_host_options host_options(std::size_t backend_threads, unsigned gateway_threads)
{
    chat_host_options o;
    o.threads = backend_threads;
    o.gateway_threads = gateway_threads;
    o.verbose = verbose_log;
    return o;
}

// A client whose reads and writes are coroutines, so many of them can chat at once on one thread. lobby_client reads
// one connection at a time.
//
// 읽기와 쓰기가 코루틴인 클라이언트. 그래서 여럿이 한 스레드에서 동시에 채팅할 수 있다. lobby_client는 한 번에 연결
// 하나만 읽는다.
struct async_client
{
    asio::ip::tcp::socket socket;
    std::uint64_t lobby_sid = 0;

    explicit async_client(asio::io_context& io)
        : socket(io)
    {}

    asio::awaitable<void> connect(std::uint16_t port)
    {
        co_await socket.async_connect(asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), port),
                                      asio::use_awaitable);
    }

    asio::awaitable<lpn::frame> read()
    {
        co_return co_await lpn::read_frame(socket);
    }

    asio::awaitable<void> open_lobby()
    {
        co_await lpn::async_write_frame(socket,
                                        lpn::make_tunnel(LOBBY, lpn::packet_type::connect, LOBBY_ANYCAST.value()));
        const lpn::frame f = co_await read();
        CHECK(f.type == lpn::packet_type::connect && f.tunnel_id() == LOBBY);
        CHECK(lpn::sid::from_value(f.server_sid) == BACKEND_SID);
        lobby_sid = f.server_sid;
    }

    asio::awaitable<void> send_msg(const google::protobuf::Message& m)
    {
        co_await lpn::async_write_frame(
            socket, lpn::make_tunnel(LOBBY, lpn::packet_type::data, lobby_sid, lpn::encode_message(m)));
    }

    // Reads one frame and requires it to be DATA on LOBBY carrying message M.
    // 프레임 하나를 읽고 그것이 메시지 M을 담은 LOBBY DATA이기를 요구한다.
    template <class M>
    asio::awaitable<M> expect()
    {
        const lpn::frame f = co_await read();
        CHECK(f.type == lpn::packet_type::data && f.tunnel_id() == LOBBY);
        CHECK(f.payload.size() >= lpn::MSGID_SIZE);
        CHECK(lpn::get_u32(f.payload.data()) == lpn::msgid_of<M>());
        co_return parse<M>(f);
    }

    template <class M>
    static M parse(const lpn::frame& f)
    {
        M m;
        CHECK(
            m.ParseFromArray(f.payload.data() + lpn::MSGID_SIZE, static_cast<int>(f.payload.size() - lpn::MSGID_SIZE)));
        return m;
    }

    asio::awaitable<void> login(const std::string& name)
    {
        chat::login_req req;
        req.set_name(name);
        co_await send_msg(req);
        CHECK((co_await expect<chat::login_res>()).error_code_() == nserror::SUCCESS);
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
        co_return res.member_count();
    }

    asio::awaitable<void> enter(std::uint16_t port, const std::string& name, std::int32_t room_id)
    {
        co_await connect(port);
        co_await open_lobby();
        co_await login(name);
        co_await join(room_id);
    }
};

bool is_msg(const lpn::frame& f, std::uint32_t msgid)
{
    return f.type == lpn::packet_type::data && f.payload.size() >= lpn::MSGID_SIZE &&
           lpn::get_u32(f.payload.data()) == msgid;
}

bool wait_for_count(chat_host& host, std::size_t expected)
{
    const auto end = std::chrono::steady_clock::now() + ARRIVE;
    while (host.gateway().session_count() != expected && std::chrono::steady_clock::now() < end)
    {
        std::this_thread::sleep_for(5ms);
    }
    return host.gateway().session_count() == expected;
}

asio::awaitable<void> sleep_for(asio::io_context& io, std::chrono::milliseconds d)
{
    asio::steady_timer t(io);
    t.expires_after(d);
    co_await t.async_wait(asio::use_awaitable);
}

// ---- send queue ----

// A client that stops reading is closed once its send queue would pass MAX_SEND_QUEUE_BYTES. The sender stays
// connected and gets every reply. Large lines and a small receive buffer on the slow client fill the kernel buffers
// and the queue after a few dozen lines. With one gateway thread both clients share a shard; with two they do not.
//
// 읽기를 멈춘 클라이언트는 송신 큐가 MAX_SEND_QUEUE_BYTES를 넘게 되면 닫힌다. 보내는 쪽은 연결을 유지하고 모든
// 응답을 받는다. 큰 줄과 느린 클라이언트의 작은 수신 버퍼 덕분에 커널 버퍼와 큐가 수십 줄 만에 찬다. gateway 스레드가
// 하나면 두 클라이언트가 샤드를 함께 쓰고, 둘이면 따로 쓴다.
void send_queue_overflow(unsigned gateway_threads)
{
    chat_host host(host_options(1, gateway_threads));
    asio::io_context io;
    async_client slow(io);
    async_client fast(io);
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
            co_await slow.enter(host.port(), "slow", 1);
            co_await fast.enter(host.port(), "fast", 1);
            CHECK(wait_for_count(host, 2));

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
                            if (is_msg(f, lpn::msgid_of<chat::chat_res>()))
                            {
                                ++acked;
                            }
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
            while (host.gateway().session_count() == 2 && sent < 5000)
            {
                co_await fast.send_msg(req);
                ++sent;
                while (sent - acked > 8 && !fast_closed)
                {
                    co_await sleep_for(io, 1ms);
                }
                CHECK(!fast_closed);
            }
            CHECK(wait_for_count(host, 1));
            while (acked < sent && !fast_closed)
            {
                co_await sleep_for(io, 1ms);
            }
            CHECK(!fast_closed);
            CHECK(acked == sent);

            // The slow client drains what the kernel still holds, then sees the close.
            // 느린 클라이언트는 커널에 남은 것을 비운 뒤 닫힘을 본다.
            bool slow_closed = false;
            try
            {
                for (;;)
                {
                    co_await slow.read();
                }
            }
            catch (const std::system_error&)
            {
                slow_closed = true;
            }
            CHECK(slow_closed);
            CHECK(host.gateway().backends_up() == 1);

            fast.socket.close();
            done = true;
        },
        asio::detached);

    io.run_for(60s);
    CHECK(done);
    CHECK(wait_for_count(host, 0));
    std::cout << "  gateway threads " << gateway_threads << ": overflow after " << sent << " lines of 32 KiB\n";
}

void test_send_queue_overflow()
{
    send_queue_overflow(1);
    send_queue_overflow(2);
}

// ---- concurrency ----

// Clients spread over 4 gateway and 4 backend threads all chat at once. Every client must receive every line of every
// sender, and each sender's lines in the order they were sent. The load test proper is DummyClient; this keeps the
// cross-shard broadcast path under CTest.
//
// gateway 스레드 4개와 뒷단 스레드 4개에 흩어진 클라이언트들이 한꺼번에 채팅한다. 모든 클라이언트는 모든 송신자의 모든
// 줄을, 송신자마다 보낸 순서대로 받아야 한다. 본격적인 부하 테스트는 DummyClient다. 이 테스트는 샤드를 넘는
// 브로드캐스트 경로를 CTest 안에 둔다.
void test_broadcast_load()
{
    constexpr int CLIENTS = 40;
    constexpr int LINES = 25;

    chat_host host(host_options(4, 4));
    asio::io_context io;
    std::vector<std::unique_ptr<async_client>> clients;
    for (int i = 0; i < CLIENTS; ++i)
    {
        clients.push_back(std::make_unique<async_client>(io));
    }
    int ready = 0;
    int finished = 0;

    for (int i = 0; i < CLIENTS; ++i)
    {
        asio::co_spawn(
            io,
            [&, i]() -> asio::awaitable<void>
            {
                async_client& c = *clients[static_cast<std::size_t>(i)];
                co_await c.enter(host.port(), "load" + std::to_string(i), 1);
                ++ready;
                while (ready < CLIENTS)
                {
                    co_await sleep_for(io, 5ms);
                }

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
                    if (!is_msg(f, lpn::msgid_of<chat::chat_noti>()))
                    {
                        continue;
                    }
                    const auto noti = async_client::parse<chat::chat_noti>(f);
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
    {
        c->socket.close();
    }
    CHECK(wait_for_count(host, 0));
}

// ---- close and abuse ----

// The gateway closes a session while one of its writes is still in flight. Each round makes the gateway answer, and a
// malformed frame right behind makes close() race the completion of that write.
//
// The answers must come from the gateway itself: DATA on a tunnel without a backend gets FAILED on the spot. An answer
// from ChatServer would arrive after the close, and nothing would race.
//
// gateway가 자기 쓰기 하나를 아직 보내는 중에 세션을 닫는다. 매 라운드마다 gateway가 답하게 하고, 바로 뒤의 잘못된
// 프레임이 close()를 그 쓰기의 완료와 경쟁시킨다.
//
// 답은 gateway 자신이 해야 한다. 뒷단이 없는 터널의 DATA에는 그 자리에서 FAILED로 답한다. ChatServer의 답은 닫힌 뒤에
// 도착하므로 아무것도 경쟁하지 않는다.
void test_close_during_write()
{
    chat_host host(host_options(1, 2));
    asio::io_context io;
    bool done = false;

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            chat::chat_req req;
            req.set_text("x");
            const std::vector<char> data = lpn::encode(lpn::make_tunnel(
                REGION, lpn::packet_type::data, lpn::sid{0, 0, REGION, 0}.value(), lpn::encode_message(req)));
            // CONNECT without a full sid
            // 온전한 sid가 없는 CONNECT
            const char bad[] = {0x00, 0x00, 0x00, 0x04, 0x01, 0x0B, 0x00, 0x00};
            std::vector<char> burst;
            for (int i = 0; i < 4; ++i)
            {
                burst.insert(burst.end(), data.begin(), data.end());
            }
            burst.insert(burst.end(), std::begin(bad), std::end(bad));

            for (int round = 0; round < 100; ++round)
            {
                async_client c(io);
                co_await c.connect(host.port());
                co_await asio::async_write(c.socket, asio::buffer(burst), asio::use_awaitable);
                // Drain until the gateway drops us.
                // gateway가 우리를 끊을 때까지 읽어 비운다.
                try
                {
                    for (;;)
                    {
                        const lpn::frame f = co_await c.read();
                        CHECK(f.type == lpn::packet_type::failed && f.tunnel_id() == REGION);
                    }
                }
                catch (const std::system_error&)
                {}
            }
            done = true;
        },
        asio::detached);

    io.run_for(60s);
    CHECK(done);
    CHECK(wait_for_count(host, 0));
    CHECK(host.gateway().backends_up() == 1);
}

// What the bytes of one connection must lead to, by the frame rules of the protocol document. Written apart from the
// server's own decoder, so that a check missing there does not go missing here too.
//
// 연결 하나의 바이트가 어떤 결과를 내야 하는지를 프로토콜 문서의 프레임 규칙으로 정한다. 서버의 디코더와 따로 쓴다.
// 그래야 거기서 빠진 검사가 여기서도 빠지지 않는다.
struct stream_verdict
{
    enum class kind
    {
        whole,    // every frame is legal and complete / 모든 프레임이 맞고 온전하다
        partial,  // the last frame waits for more bytes / 마지막 프레임이 바이트를 더 기다린다
        malformed // a frame breaks the rules: the gateway must close / 규칙을 깬 프레임이 있다: gateway가 닫아야 한다
    };
    kind what = kind::whole;
    int noops = 0; // noop_req before the end or the bad frame / 끝이나 잘못된 프레임 앞의 noop_req 수
    // DATA reached ChatServer, which closes a session whose payload does not parse
    // DATA가 ChatServer에 간다. ChatServer는 페이로드가 파싱되지 않는 세션을 닫는다
    bool to_backend = false;
};

stream_verdict judge(const std::vector<char>& bytes)
{
    stream_verdict v;
    std::size_t at = 0;
    while (at < bytes.size())
    {
        v.what = stream_verdict::kind::partial;
        if (bytes.size() - at < lpn::FRAME_LEN_SIZE)
        {
            return v;
        }
        const std::size_t len = lpn::get_u32(bytes.data() + at);
        if (len < lpn::LPN_HEADER_SIZE || len > lpn::MAX_FRAME_SIZE)
        {
            v.what = stream_verdict::kind::malformed;
            return v;
        }
        at += lpn::FRAME_LEN_SIZE;
        if (bytes.size() - at < len)
        {
            return v;
        }
        const auto type = static_cast<lpn::packet_type>(bytes[at]);
        const auto param = static_cast<std::uint8_t>(bytes[at + 1]);
        if (lpn::is_tunnel_packet(type))
        {
            const std::size_t head = lpn::LPN_HEADER_SIZE + lpn::SERVER_SID_SIZE;
            const std::size_t payload = len < head ? 0 : len - head;
            const bool short_data = type == lpn::packet_type::data && payload > 0 && payload < lpn::MSGID_SIZE;
            if (param >= lpn::TUNNEL_COUNT || len < head || short_data)
            {
                v.what = stream_verdict::kind::malformed;
                return v;
            }
            v.to_backend = v.to_backend || (type == lpn::packet_type::data && payload > 0);
        }
        else if (type == lpn::packet_type::heartbeat &&
                 param == static_cast<std::uint8_t>(lpn::heartbeat_command::noop_req))
        {
            ++v.noops;
        }
        at += len;
        v.what = stream_verdict::kind::whole;
    }
    return v;
}

// Fuzzing over the network: each connection sends random frames, mostly well-framed with a defined type, a tunnel id
// near the limit and a payload behind a known msgid, sometimes raw noise. judge() says what must follow: malformed
// bytes close the connection, whole ones get every heartbeat answered, and a partial frame is waited for. Meanwhile a
// client that was there before keeps chatting in its room. Neither process may go down and the link between them must
// stay up. Fixed seed, so a failure repeats. protobuf logging is silenced meanwhile (random strings are not UTF-8).
//
// 네트워크를 거친 퍼징: 연결마다 임의 프레임을 보낸다. 대부분은 프레임 경계가 맞고 정의된 type, 한계 근처의 터널 id,
// 알려진 msgid 뒤의 페이로드를 갖는다. 가끔은 날것의 잡음이다. 무엇이 따라와야 하는지는 judge()가 정한다: 잘못된
// 바이트는 연결을 닫고, 온전하면 모든 하트비트에 답이 오고, 덜 온 프레임은 기다린다. 그동안 먼저 와 있던 클라이언트는
// 자기 방에서 계속 채팅한다. 어느 쪽 서버도 죽으면 안 되고 둘 사이의 link는 살아 있어야 한다. 시드가 고정이라 실패가
// 재현된다. 그동안 protobuf 로그를 끈다(임의 문자열은 UTF-8이 아니다).
void test_fuzz_frames()
{
    // far from the ids a random payload produces, so no fuzzing client joins it
    // 임의 페이로드가 만드는 번호와 멀다. 그래서 퍼징하는 클라이언트가 들어오지 않는다
    constexpr std::int32_t ROOM = 1'000'000'007;

    google::protobuf::LogHandler* const old_handler = google::protobuf::SetLogHandler(nullptr);
    chat_host host(host_options(2, 2));

    std::mt19937 rng(0x5EED17u);
    const auto rnd = [&](std::uint32_t n)
    {
        return static_cast<std::uint32_t>(rng() % n);
    };
    const std::uint32_t msgids[] = {lpn::msgid_of<chat::login_req>(),      lpn::msgid_of<chat::chat_req>(),
                                    lpn::msgid_of<chat::chat_noti>(),      lpn::msgid_of<chat::join_room_req>(),
                                    lpn::msgid_of<chat::leave_room_req>(), lpn::msgid_of<chat::room_list_req>()};

    asio::io_context io;
    async_client bystander(io);
    int answered = 0;
    int closed = 0;           // because of a malformed frame / 잘못된 프레임 때문에
    int closed_by_server = 0; // because of a payload ChatServer refused / ChatServer가 거부한 페이로드 때문에
    int waiting = 0;
    bool done = false;

    // one line and its two answers / 채팅 한 줄과 그 답 둘
    const auto chat_once = [](async_client& who, std::string text) -> asio::awaitable<void>
    {
        chat::chat_req req;
        req.set_text(text);
        co_await who.send_msg(req);
        CHECK((co_await who.expect<chat::chat_res>()).error_code_() == nserror::SUCCESS);
        CHECK((co_await who.expect<chat::chat_noti>()).text() == text);
    };

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            co_await bystander.enter(host.port(), "bystander", ROOM);

            for (int round = 0; round < 150; ++round)
            {
                // shared: the timer below may complete after this round has moved on
                // 공유한다: 아래 타이머는 이 라운드가 지나간 뒤에 완료될 수 있다
                const auto c = std::make_shared<async_client>(io);
                co_await c->connect(host.port());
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
                        {
                            out.push_back(static_cast<char>(rnd(256)));
                        }
                        continue;
                    }
                    std::vector<char> body;
                    body.push_back(static_cast<char>(rnd(8)));
                    body.push_back(static_cast<char>(rnd(2) ? 11 : rnd(40)));
                    const std::uint32_t sid_bytes = rnd(4) == 0 ? rnd(8) : 8;
                    for (std::uint32_t j = 0; j < sid_bytes; ++j)
                    {
                        body.push_back(static_cast<char>(j == 5 ? 11 : rnd(2)));
                    }
                    if (rnd(2))
                    {
                        char id[lpn::MSGID_SIZE];
                        lpn::put_u32(id, msgids[rnd(6)]);
                        body.insert(body.end(), id, id + lpn::MSGID_SIZE);
                    }
                    const std::uint32_t n = rnd(24);
                    for (std::uint32_t j = 0; j < n; ++j)
                    {
                        body.push_back(static_cast<char>(rnd(256)));
                    }
                    char len[lpn::FRAME_LEN_SIZE];
                    lpn::put_u32(len, static_cast<std::uint32_t>(body.size()));
                    out.insert(out.end(), len, len + lpn::FRAME_LEN_SIZE);
                    out.insert(out.end(), body.begin(), body.end());
                }
                // A heartbeat last: its reply means the connection survived everything before it.
                // 마지막에 하트비트: 그 응답은 연결이 앞의 모든 것을 견뎠다는 뜻이다.
                const std::vector<char> hb = lpn::encode(lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
                out.insert(out.end(), hb.begin(), hb.end());

                // Sometimes the end comes in a second write, so the gateway has to put a frame together, or never.
                // 가끔은 끝부분이 두 번째 쓰기로 와서 gateway가 프레임을 이어 붙여야 하거나, 끝내 오지 않는다.
                std::size_t late = rnd(4) == 0 ? 1 + rnd(static_cast<std::uint32_t>(hb.size()) - 1) : 0;
                if (late > 0 && rnd(2) == 0)
                {
                    out.resize(out.size() - late);
                    late = 0;
                }
                const stream_verdict expected = judge(out);
                const bool stays_open = expected.what == stream_verdict::kind::partial;

                int replies = 0;
                // shared with the timer handler, like c
                // c처럼 타이머 핸들러와 공유한다
                const auto timed_out = std::make_shared<bool>(false);
                asio::steady_timer limit(io);
                try
                {
                    co_await asio::async_write(c->socket, asio::buffer(out.data(), out.size() - late),
                                               asio::use_awaitable);
                    // The bystander's line is answered while this connection is being handled.
                    // 이 연결이 처리되는 동안 먼저 와 있던 클라이언트의 줄에 답이 온다.
                    co_await chat_once(bystander, "round " + std::to_string(round));
                    if (late > 0)
                    {
                        co_await asio::async_write(c->socket, asio::buffer(out.data() + out.size() - late, late),
                                                   asio::use_awaitable);
                    }
                    // Long for an answer or a close that must come, short for a frame that stays partial.
                    // 와야 하는 답이나 닫힘은 오래 기다리고, 덜 온 채로 남는 프레임은 짧게 기다린다.
                    limit.expires_after(stays_open ? 200ms : 5000ms);
                    limit.async_wait(
                        [c, timed_out](const std::error_code& ec)
                        {
                            if (!ec)
                            {
                                *timed_out = true;
                                c->socket.close();
                            }
                        });
                    while (expected.what != stream_verdict::kind::whole || replies < expected.noops)
                    {
                        const lpn::frame f = co_await c->read();
                        replies += f.type == lpn::packet_type::heartbeat &&
                                   f.param == static_cast<std::uint8_t>(lpn::heartbeat_command::noop_res);
                    }
                }
                catch (const std::system_error&)
                {}
                limit.cancel();
                // Close now: the cancelled timer handler keeps c alive until it runs, and wait_for_count below
                // blocks this thread.
                //
                // 지금 닫는다: 취소된 타이머 핸들러는 실행될 때까지 c를 살려 두고, 아래 wait_for_count는 이 스레드를
                // 막는다.
                const bool all_answered = expected.what == stream_verdict::kind::whole && replies == expected.noops;
                const bool was_closed = !all_answered && !*timed_out;
                std::error_code ignored;
                c->socket.close(ignored);

                if (expected.what == stream_verdict::kind::malformed)
                {
                    if (!was_closed)
                    {
                        std::cout << "  round " << round << ": still open after a malformed frame\n";
                    }
                    CHECK(was_closed);
                    ++closed;
                }
                else if (was_closed)
                {
                    if (!expected.to_backend)
                    {
                        std::cout << "  round " << round << ": closed without a reason\n";
                    }
                    CHECK(expected.to_backend);
                    ++closed_by_server;
                }
                else
                {
                    if (!stays_open && !all_answered)
                    {
                        std::cout << "  round " << round << ": " << replies << " of " << expected.noops
                                  << " heartbeats answered\n";
                    }
                    CHECK(stays_open || all_answered);
                    ++(stays_open ? waiting : answered);
                }
            }
            CHECK(wait_for_count(host, 1)); // the bystander / 먼저 와 있던 클라이언트
            CHECK(host.gateway().backends_up() == 1);

            // A new client meets the bystander in its room, and both get the line.
            // 새 클라이언트가 방에서 먼저 와 있던 클라이언트를 만나고, 둘 다 그 줄을 받는다.
            async_client c(io);
            co_await c.connect(host.port());
            co_await c.open_lobby();
            co_await c.login("after-fuzz");
            CHECK(co_await c.join(ROOM) == 2);
            const auto joined = co_await bystander.expect<chat::room_member_noti>();
            CHECK(joined.joined() && joined.name() == "after-fuzz");
            co_await chat_once(c, "still here");
            CHECK((co_await bystander.expect<chat::chat_noti>()).text() == "still here");
            done = true;
        },
        asio::detached);

    io.run_for(100s);
    CHECK(done);
    CHECK(answered > 0 && closed > 0 && waiting > 0);
    std::cout << "  " << answered << " connections answered, " << closed << " closed for a malformed frame, "
              << closed_by_server << " closed by ChatServer, " << waiting << " left waiting\n";
    google::protobuf::SetLogHandler(old_handler);
}

// ---- limits ----

// Connections above max_sessions are closed right after accept; the ones inside the limit stay.
// max_sessions를 넘는 연결은 accept 직후 닫힌다. 한도 안의 연결은 남는다.
void test_max_sessions_enforced()
{
    chat_host_options o = host_options(1, 1);
    o.max_sessions = 2;
    chat_host host(o);
    const asio::ip::tcp::endpoint ep(asio::ip::make_address("127.0.0.1"), host.port());

    asio::io_context io;
    lobby_client a(io, host.port());
    lobby_client b(io, host.port());
    a.open();
    b.open();
    CHECK(wait_for_count(host, 2));
    asio::ip::tcp::socket c(io);
    c.connect(
        ep); // the OS completes the handshake; the gateway then closes it / OS가 핸드셰이크를 끝내고 gateway가 닫는다

    // the third reads end-of-stream (or a reset) instead of staying open
    // 세 번째는 열려 있지 않고 스트림 끝(또는 reset)을 읽는다
    std::error_code ec;
    bool done = false;
    char byte = 0;
    asio::async_read(c, asio::buffer(&byte, 1),
                     [&](std::error_code e, std::size_t)
                     {
                         ec = e;
                         done = true;
                     });
    io.restart();
    io.run_for(ARRIVE);
    CHECK(done);
    CHECK(ec == asio::error::eof || ec == asio::error::connection_reset);
    CHECK(host.gateway().session_count() == 2);

    // the ones inside the limit still work
    // 한도 안의 연결은 여전히 동작한다
    chat::login_req req;
    req.set_name("inside");
    a.send(req);
    CHECK(a.expect<chat::login_res>().error_code_() == nserror::SUCCESS);
}

wirecore::gateway_options gateway_alone()
{
    wirecore::gateway_options g;
    g.ip = "127.0.0.1";
    g.port = 0;
    g.backlog = wirecore::testing::TEST_BACKLOG;
    g.max_sessions = wirecore::testing::TEST_MAX_SESSIONS;
    // never connected to: init_instance() does not connect
    // 연결하지 않는다: init_instance()는 connect하지 않는다
    g.link.peers.push_back({BACKEND_SID, "tcp://127.0.0.1:1"});
    return g;
}

// Between init_instance() and start() the port is held: a client can connect and send, but nothing is accepted. start()
// then accepts the queued connection and handles the bytes that waited in the kernel.
//
// init_instance()와 start() 사이에는 포트를 쥐고 있다. 클라이언트는 연결하고 보낼 수 있지만 아무것도 accept하지
// 않는다. 그다음 start()가 기다리던 연결을 accept하고 커널에서 기다리던 바이트를 처리한다.
void test_connect_before_start()
{
    wirecore::gateway_server gateway(gateway_alone());
    gateway.init_instance();

    asio::io_context io;
    async_client c(io);
    bool done = false;
    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            co_await c.connect(gateway.port());
            co_await lpn::async_write_frame(c.socket, lpn::make_heartbeat(lpn::heartbeat_command::noop_req));
            co_await sleep_for(io, 300ms);
            CHECK(gateway.session_count() == 0);

            gateway.start();
            const lpn::frame f = co_await c.read();
            CHECK(f.type == lpn::packet_type::heartbeat);
            CHECK(f.param == static_cast<std::uint8_t>(lpn::heartbeat_command::noop_res));
            CHECK(gateway.session_count() == 1);
            done = true;
        },
        asio::detached);
    io.run_for(ARRIVE);
    CHECK(done);
}

// An unknown packet type is ignored and the connection stays: new types are the extension point. PINGREQ gets PINGRES.
// 모르는 패킷 타입은 무시하고 연결은 남는다. 새 타입이 확장 지점이다. PINGREQ에는 PINGRES로 답한다.
void test_unknown_type_and_ping()
{
    wirecore::gateway_server gateway(gateway_alone());
    gateway.init_instance();
    gateway.start();

    asio::io_context io;
    async_client c(io);
    bool done = false;
    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void>
        {
            co_await c.connect(gateway.port());
            lpn::frame unknown;
            unknown.type = static_cast<lpn::packet_type>(0x7F);
            co_await lpn::async_write_frame(c.socket, unknown);
            co_await lpn::async_write_frame(c.socket, lpn::make_heartbeat(lpn::heartbeat_command::ping_req));
            const lpn::frame f = co_await c.read();
            CHECK(f.type == lpn::packet_type::heartbeat);
            CHECK(f.param == static_cast<std::uint8_t>(lpn::heartbeat_command::ping_res));
            done = true;
        },
        asio::detached);
    io.run_for(ARRIVE);
    CHECK(done);
}

// Whether ChatServer's backend passes pre_init_instance() with this log folder; "" writes no file.
// 이 로그 폴더로 ChatServer의 뒷단이 pre_init_instance()를 통과하는지. ""는 파일을 쓰지 않는다.
bool pre_inits_with_log_folder(const std::string& folder)
{
    wirecore::backend_file file;
    file.bind_port = 19101; // never bound here / 여기서는 bind하지 않는다
    file.log.set_dir(folder);
    file.log.set_console(false);
    chat_shared shared{chat_options{}};
    wirecore::backend_app app(
        "load_test",
        [file](const std::string&)
        {
            return file;
        },
        [&shared](std::size_t shard_index, const wirecore::backend_config&)
        {
            return std::make_unique<chat_service>(shared, shard_index);
        });
    std::vector<std::string> args = {"load_test", "--ip", "127.0.0.1", "--config", "unused"};
    std::vector<char*> argv;
    for (std::string& a : args)
    {
        argv.push_back(a.data());
    }
    const bool ok = app.pre_init_instance(static_cast<int>(argv.size()), argv.data());
    app.exit_instance();
    return ok;
}

// ChatServer does not start without the log file it was asked for. The folder cannot be made below a regular file. The
// "cannot start the logger" line on stderr is expected.
//
// ChatServer는 요청받은 로그 파일 없이 시작하지 않는다. 일반 파일 아래에는 폴더를 만들 수 없다. stderr의 "cannot start
// the logger" 줄은 정상이다.
void test_log_folder_that_cannot_be_made()
{
    const std::filesystem::path blocker = std::filesystem::temp_directory_path() / "strandwire_load_test_blocker";
    std::ofstream(blocker) << "not a folder";
    const std::u8string folder = (blocker / "logs").u8string();
    CHECK(!pre_inits_with_log_folder(std::string(folder.begin(), folder.end())));
    CHECK(pre_inits_with_log_folder(""));
    std::filesystem::remove(blocker);
}

// init_instance() must throw, name both words, and open no socket.
// init_instance()는 throw하고, 두 단어를 말하고, 소켓을 열지 않아야 한다.
void expect_refused(const wirecore::gateway_options& o, const std::string& word, const std::string& other)
{
    wirecore::gateway_server refused(o);
    bool threw = false;
    try
    {
        refused.init_instance();
    }
    catch (const std::runtime_error& e)
    {
        threw = true;
        const std::string what = e.what();
        CHECK(what.find(word) != std::string::npos);
        CHECK(what.find(other) != std::string::npos);
    }
    CHECK(threw);
    CHECK(refused.port() == 0);
}

// A backlog above the OS limit is refused before any port is taken; a backlog equal to the limit is fine. Where the OS
// limit is unknown (Windows) there is nothing to check.
//
// OS 한도보다 큰 backlog는 포트를 잡기 전에 거부된다. 한도와 같은 backlog는 괜찮다. OS 한도를 모르는
// 환경(Windows)에서는 검사할 것이 없다.
void test_backlog_above_os_limit()
{
    const auto limit = wirecore::os_limits::listen_backlog_limit();
    if (!limit)
    {
        std::cout << "  skipped: the OS has no limit\n";
        return;
    }
    wirecore::gateway_options o = gateway_alone();
    o.backlog = *limit + 1;
    expect_refused(o, "backlog", std::to_string(*limit));

    o.backlog = *limit;
    wirecore::gateway_server accepted(o);
    accepted.init_instance();
    CHECK(accepted.port() != 0);
}

// A max_sessions the open-files limit cannot hold is refused before any port is taken.
// 열린 파일 수 한도가 담지 못하는 max_sessions는 포트를 잡기 전에 거부된다.
void test_max_sessions_above_file_limit()
{
    const auto files = wirecore::os_limits::open_files_limit();
    // the constructor refuses more sessions than one shard has slots, before this check
    // 샤드 하나의 slot보다 많은 세션은 이 검사 전에 생성자가 거부한다
    if (!files || *files > static_cast<long long>(wirecore::gateway_shard::CTX_SLOT_MASK))
    {
        std::cout << "  skipped: no limit to exceed\n";
        return;
    }
    wirecore::gateway_options o = gateway_alone();
    o.max_sessions = static_cast<unsigned>(*files); // the reserve does not fit / 여유분이 들어가지 않는다
    expect_refused(o, "max_sessions", "ulimit -n");
}

// Prints the name first, so a failed CHECK names its test.
// 이름을 먼저 찍는다. 그래서 실패한 CHECK가 자기 테스트를 알린다.
void run(const char* name, void (*test)())
{
    std::cout << name << "\n";
    test();
}

} // namespace

int main(int argc, char* argv[])
{
    wirecore::testing::init();
    verbose_log = argc > 1 && std::strcmp(argv[1], "--verbose") == 0;

    run("test_backlog_above_os_limit", &test_backlog_above_os_limit);
    run("test_max_sessions_above_file_limit", &test_max_sessions_above_file_limit);
    run("test_log_folder_that_cannot_be_made", &test_log_folder_that_cannot_be_made);
    run("test_connect_before_start", &test_connect_before_start);
    run("test_unknown_type_and_ping", &test_unknown_type_and_ping);
    run("test_max_sessions_enforced", &test_max_sessions_enforced);
    run("test_close_during_write", &test_close_during_write);
    run("test_send_queue_overflow", &test_send_queue_overflow);
    run("test_broadcast_load", &test_broadcast_load);
    run("test_fuzz_frames", &test_fuzz_frames);

    std::cout << "load_test OK\n";
    return 0;
}
