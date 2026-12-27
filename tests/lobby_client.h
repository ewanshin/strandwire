#pragma once

// A raw LPN client for tests: one TCP connection, the LOBBY tunnel, protobuf messages in DATA, reads with a time
// limit. Messages read while waiting for another one are kept, in order, for the next
// read, so a test can wait for a reply and still check every notice that came before it.
//
// The caller owns the io_context. Clients used by one thread share one, which keeps the file descriptor count low (the
// default macOS shell limit is 256); another thread needs its own. A read runs the io_context until its own operation
// has finished or been cancelled, so no operation is left for another client's read to run.
//
//   asio::io_context io;
//   lobby_client c(io, port);  c.open();              TCP connect, then CONNECT LOBBY (anycast)
//   c.send(req);           c.wait<M>();               the first M; what came before stays queued
//   c.next();              c.expect<M>();             the next message; the next one, which must be an M
//   c.expect_quiet();      c.disconnect();            c.close();  c.wait_closed();
//
// 테스트용 LPN 클라이언트: TCP 연결 하나, LOBBY 터널, DATA에 담은 protobuf 메시지, 시간 한도가 있는 읽기. 다른 메시지를
// 기다리는 동안 읽은 메시지는 순서대로 보관해 다음 읽기에 준다. 그래서 테스트는 답을 기다리면서도 그 앞에 온 모든 알림을
// 확인할 수 있다.
//
// io_context는 부르는 쪽이 갖는다. 한 스레드가 쓰는 클라이언트들은 하나를 함께 써서 file descriptor 수를 낮게 둔다(macOS
// 셸의 기본 한도는 256이다). 다른 스레드는 자기 것이 필요하다. 읽기는 자기 작업이 끝나거나 취소될 때까지 io_context를
// 돌리므로, 다른 클라이언트의 읽기가 돌릴 작업이 남지 않는다.
//
//   asio::io_context io;
//   lobby_client c(io, port);  c.open();              TCP 연결, 그다음 CONNECT LOBBY(anycast)
//   c.send(req);           c.wait<M>();               첫 M. 그 앞에 온 것은 큐에 남는다
//   c.next();              c.expect<M>();             다음 메시지. 다음 메시지이며 M이어야 한다
//   c.expect_quiet();      c.disconnect();            c.close();  c.wait_closed();

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include <asio.hpp>
#include <google/protobuf/message.h>

#include "wirecore/lpn/frame.h"
#include "wirecore/lpn/frame_io.h"
#include "wirecore/lpn/msgid.h"
#include "wirecore/lpn/sid.h"
#include "wirecore/lpn/wire.h"

namespace lobby_test
{

using namespace std::chrono_literals;

// how long a test waits for something to arrive / 테스트가 무언가 도착하기를 기다리는 시간
constexpr std::chrono::milliseconds ARRIVE{10000};
// how long a test waits to see that nothing arrives / 아무것도 오지 않음을 보려고 기다리는 시간
constexpr std::chrono::milliseconds QUIET{200};

constexpr std::uint8_t LOBBY = static_cast<std::uint8_t>(wirecore::lpn::tunnel::lobby);

[[noreturn]] inline void fail(const char* file, int line, const std::string& what)
{
    std::cerr << file << ":" << line << " CHECK failed: " << what << "\n";
    std::exit(1);
}

#define LOBBY_CHECK(cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
            ::lobby_test::fail(__FILE__, __LINE__, #cond);                                                             \
    }                                                                                                                  \
    while (0)

// One LOBBY message as received: its msgid and protobuf body.
// 받은 LOBBY 메시지 하나: msgid와 protobuf 본문.
struct message
{
    std::uint32_t msgid = 0;
    std::vector<char> body;

    template <class M>
    bool is() const
    {
        return msgid == wirecore::lpn::msgid_of<M>();
    }

    // Checks the type and parses.
    // 타입을 확인하고 파싱한다.
    template <class M>
    M as() const
    {
        if (!is<M>())
        {
            fail(__FILE__, __LINE__,
                 "expected " + M::descriptor()->full_name() + ", got msgid " + std::to_string(msgid));
        }
        M m;
        LOBBY_CHECK(m.ParseFromArray(body.data(), static_cast<int>(body.size())));
        return m;
    }
};

class lobby_client
{
public:
    lobby_client(asio::io_context& io, std::uint16_t port)
        : io_(io),
          socket_(io)
    {
        socket_.connect({asio::ip::make_address("127.0.0.1"), port});
        socket_.set_option(asio::ip::tcp::no_delay(true));
    }

    lobby_client(const lobby_client&) = delete;
    lobby_client& operator=(const lobby_client&) = delete;

    // CONNECT LOBBY (anycast) and its answer. Returns the sid bound.
    // CONNECT LOBBY(anycast)와 그 답. 바인딩된 sid를 돌려준다.
    std::uint64_t open()
    {
        send_frame(wirecore::lpn::make_tunnel(LOBBY, wirecore::lpn::packet_type::connect, lobby_anycast()));
        const wirecore::lpn::frame f = read_tunnel_frame(ARRIVE);
        LOBBY_CHECK(f.type == wirecore::lpn::packet_type::connect);
        sid_ = f.server_sid;
        return sid_;
    }

    // DISCONNECT LOBBY and its answer. Messages that were still on the way are kept for next().
    // DISCONNECT LOBBY와 그 답. 아직 오던 메시지는 next()를 위해 보관한다.
    void disconnect()
    {
        send_frame(wirecore::lpn::make_tunnel(LOBBY, wirecore::lpn::packet_type::disconnect, sid_));
        const wirecore::lpn::frame f = read_tunnel_frame(ARRIVE);
        LOBBY_CHECK(f.type == wirecore::lpn::packet_type::disconnect);
    }

    void send(const google::protobuf::Message& m)
    {
        send_payload(wirecore::lpn::encode_message(m));
    }

    // m, then DISCONNECT LOBBY, in one write: the gateway reads both from one segment and passes them to the backend
    // in one batch, so the backend handles the DISCONNECT right after m. The answer is not read.
    //
    // m과 DISCONNECT LOBBY를 쓰기 한 번에. gateway는 둘을 세그먼트 하나에서 읽어 묶음 하나로 뒷단에 넘긴다. 그래서
    // 뒷단은 m 바로 뒤에 DISCONNECT를 처리한다. 답은 읽지 않는다.
    void send_then_disconnect(const google::protobuf::Message& m)
    {
        std::vector<char> bytes = wirecore::lpn::encode(wirecore::lpn::make_tunnel(
            LOBBY, wirecore::lpn::packet_type::data, sid_, wirecore::lpn::encode_message(m)));
        const std::vector<char> last =
            wirecore::lpn::encode(wirecore::lpn::make_tunnel(LOBBY, wirecore::lpn::packet_type::disconnect, sid_));
        bytes.insert(bytes.end(), last.begin(), last.end());
        asio::write(socket_, asio::buffer(bytes));
    }

    // m, DISCONNECT LOBBY and CONNECT LOBBY in one write, then both answers: the tunnel is open again, and the server
    // had no pause after m. Returns what arrived before the DISCONNECT answer. Whatever arrives after that answer
    // stays queued: it was sent to a closed or a reopened tunnel.
    //
    // m, DISCONNECT LOBBY, CONNECT LOBBY를 쓰기 한 번에 보내고 두 답을 읽는다. 터널은 다시 열리고, 서버에는 m 뒤에 쉴
    // 틈이 없다. DISCONNECT의 답보다 먼저 온 것을 돌려준다. 그 답 뒤에 온 것은 큐에 남는다. 닫힌 터널이나 다시 연
    // 터널에 보낸 것이다.
    std::vector<message> send_then_reopen(const google::protobuf::Message& m)
    {
        std::vector<char> bytes = wirecore::lpn::encode(wirecore::lpn::make_tunnel(
            LOBBY, wirecore::lpn::packet_type::data, sid_, wirecore::lpn::encode_message(m)));
        for (const wirecore::lpn::frame& f :
             {wirecore::lpn::make_tunnel(LOBBY, wirecore::lpn::packet_type::disconnect, sid_),
              wirecore::lpn::make_tunnel(LOBBY, wirecore::lpn::packet_type::connect, lobby_anycast())})
        {
            const std::vector<char> more = wirecore::lpn::encode(f);
            bytes.insert(bytes.end(), more.begin(), more.end());
        }
        asio::write(socket_, asio::buffer(bytes));
        LOBBY_CHECK(read_tunnel_frame(ARRIVE).type == wirecore::lpn::packet_type::disconnect);
        std::vector<message> before = take_queued();
        const wirecore::lpn::frame f = read_tunnel_frame(ARRIVE);
        LOBBY_CHECK(f.type == wirecore::lpn::packet_type::connect);
        sid_ = f.server_sid;
        return before;
    }

    // The messages already read and not yet taken, in order. Reads nothing.
    // 이미 읽었고 아직 가져가지 않은 메시지를 순서대로. 새로 읽지 않는다.
    std::vector<message> take_queued()
    {
        std::vector<message> out(std::make_move_iterator(queued_.begin()), std::make_move_iterator(queued_.end()));
        queued_.clear();
        return out;
    }

    // A DATA frame with any payload.
    // 아무 페이로드나 담은 DATA 프레임.
    void send_payload(std::span<const char> payload)
    {
        send_frame(wirecore::lpn::make_tunnel(LOBBY, wirecore::lpn::packet_type::data, sid_, payload));
    }

    // The next message, or nullopt after `limit`. Fails on a frame that is not LOBBY DATA.
    // 다음 메시지. `limit` 뒤에는 nullopt. LOBBY DATA가 아닌 프레임이면 실패한다.
    std::optional<message> try_next(std::chrono::milliseconds limit = ARRIVE)
    {
        if (!queued_.empty())
        {
            message m = std::move(queued_.front());
            queued_.pop_front();
            return m;
        }
        return read_message(limit);
    }

    message next(std::chrono::milliseconds limit = ARRIVE)
    {
        std::optional<message> m = try_next(limit);
        LOBBY_CHECK(m.has_value());
        return std::move(*m);
    }

    template <class M>
    M expect()
    {
        return next().as<M>();
    }

    // The first M from now; the messages before it stay queued, in order.
    // 지금부터 첫 M. 그 앞의 메시지는 순서대로 큐에 남는다.
    template <class M>
    M wait()
    {
        for (auto it = queued_.begin(); it != queued_.end(); ++it)
        {
            if (it->is<M>())
            {
                M m = it->as<M>();
                queued_.erase(it);
                return m;
            }
        }
        for (;;)
        {
            std::optional<message> m = read_message(ARRIVE);
            LOBBY_CHECK(m.has_value());
            if (m->is<M>())
            {
                return m->as<M>();
            }
            queued_.push_back(std::move(*m));
        }
    }

    void expect_quiet(std::chrono::milliseconds limit = QUIET)
    {
        LOBBY_CHECK(queued_.empty());
        LOBBY_CHECK(!read_message(limit).has_value());
    }

    // True once the server closed the connection within `limit`; what arrives before is dropped.
    // `limit` 안에 서버가 연결을 닫으면 true. 그 전에 오는 것은 버린다.
    bool wait_closed(std::chrono::milliseconds limit = ARRIVE)
    {
        const auto end = std::chrono::steady_clock::now() + limit;
        for (;;)
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= end)
            {
                return false;
            }
            const status st = read_frame(std::chrono::duration_cast<std::chrono::milliseconds>(end - now));
            if (st == status::closed)
            {
                return true;
            }
            if (st == status::timeout)
            {
                return false;
            }
        }
    }

    void close()
    {
        std::error_code ec;
        socket_.shutdown(asio::ip::tcp::socket::shutdown_both, ec);
        socket_.close(ec);
    }

private:
    // LOBBY anycast: the typed sid every LOBBY server accepts
    // LOBBY anycast: 모든 LOBBY 서버가 받는, type을 담은 sid
    static std::uint64_t lobby_anycast()
    {
        return wirecore::lpn::sid{0, 0, LOBBY, 0}.value();
    }

    enum class status
    {
        frame,
        closed,
        timeout,
    };

    void send_frame(const wirecore::lpn::frame& f)
    {
        wirecore::lpn::write_frame(socket_, f);
    }

    std::optional<message> read_message(std::chrono::milliseconds limit)
    {
        const status st = read_frame(limit);
        if (st == status::timeout)
        {
            return std::nullopt;
        }
        LOBBY_CHECK(st == status::frame);
        LOBBY_CHECK(frame_.type == wirecore::lpn::packet_type::data);
        LOBBY_CHECK(frame_.tunnel_id() == LOBBY);
        LOBBY_CHECK(frame_.payload.size() >= wirecore::lpn::MSGID_SIZE);
        message m;
        m.msgid = wirecore::lpn::get_u32(frame_.payload.data());
        m.body.assign(frame_.payload.begin() + wirecore::lpn::MSGID_SIZE, frame_.payload.end());
        return m;
    }

    // The next tunnel control frame; DATA read meanwhile is queued.
    // 다음 터널 제어 프레임. 그 사이에 읽은 DATA는 큐에 넣는다.
    wirecore::lpn::frame read_tunnel_frame(std::chrono::milliseconds limit)
    {
        for (;;)
        {
            LOBBY_CHECK(read_frame(limit) == status::frame);
            if (frame_.type != wirecore::lpn::packet_type::data)
            {
                LOBBY_CHECK(frame_.tunnel_id() == LOBBY);
                return frame_;
            }
            message m;
            LOBBY_CHECK(frame_.payload.size() >= wirecore::lpn::MSGID_SIZE);
            m.msgid = wirecore::lpn::get_u32(frame_.payload.data());
            m.body.assign(frame_.payload.begin() + wirecore::lpn::MSGID_SIZE, frame_.payload.end());
            queued_.push_back(std::move(m));
        }
    }

    status read_frame(std::chrono::milliseconds limit)
    {
        char len[wirecore::lpn::FRAME_LEN_SIZE];
        status st = read_exact(asio::buffer(len), limit);
        if (st != status::frame)
        {
            return st;
        }
        std::vector<char> body(wirecore::lpn::get_u32(len));
        // the rest of a frame whose length arrived is not waited for with the short limit
        // 길이가 도착한 프레임의 나머지는 짧은 한도로 기다리지 않는다
        st = read_exact(asio::buffer(body), ARRIVE);
        if (st != status::frame)
        {
            return status::closed;
        }
        frame_ = wirecore::lpn::decode_body(body);
        return status::frame;
    }

    status read_exact(asio::mutable_buffer buf, std::chrono::milliseconds limit)
    {
        bool done = false;
        std::error_code ec;
        asio::async_read(socket_, buf,
                         [&](std::error_code e, std::size_t)
                         {
                             ec = e;
                             done = true;
                         });
        io_.restart();
        io_.run_for(limit);
        if (!done)
        {
            socket_.cancel();
            io_.restart();
            io_.run();
            if (!done || ec == asio::error::operation_aborted)
            {
                return status::timeout;
            }
        }
        return ec ? status::closed : status::frame;
    }

    asio::io_context& io_;
    asio::ip::tcp::socket socket_;
    std::uint64_t sid_ = 0;
    wirecore::lpn::frame frame_;
    std::deque<message> queued_;
};

} // namespace lobby_test
