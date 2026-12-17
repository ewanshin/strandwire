#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <asio.hpp>

#include "chat.pb.h"
#include "common/lpn/dispatcher.h"
#include "common/lpn/frame.h"

// One load-test connection: opens the LOBBY tunnel, logs in, then sends a chat line every
// `interval` and a NOOP heartbeat every lpn::HEARTBEAT_INTERVAL. Each chat line ends with "#<seq>";
// when the server echoes the line back, the round trip is recorded as a latency sample.
//
// 부하 테스트 연결 하나: LOBBY 터널을 열고 로그인한 뒤, `interval`마다 채팅 한 줄과
// lpn::HEARTBEAT_INTERVAL마다 NOOP 하트비트를 보낸다. 채팅 줄은 "#<seq>"로 끝나며, 서버가 그 줄을
// 되돌려 보내면 왕복 시간을 지연 표본으로 기록한다.
class dummy_session : public std::enable_shared_from_this<dummy_session>
{
public:
    dummy_session(asio::io_context& io, int index, std::chrono::milliseconds interval);

    void start(asio::ip::tcp::endpoint target);
    bool logged_in() const noexcept
    {
        return logged_in_;
    }
    // Still connected: false once the server or an error closed the session.
    // 아직 연결됨: 서버나 오류가 세션을 닫았으면 false.
    bool connected() const noexcept
    {
        return socket_.is_open();
    }
    std::size_t chats_received() const noexcept
    {
        return chats_received_;
    }
    // Round trips in milliseconds: chat_req sent -> own chat_noti received.
    // 왕복 시간(밀리초): chat_req 송신 -> 자기 chat_noti 수신.
    const std::vector<double>& latencies_ms() const noexcept
    {
        return latencies_ms_;
    }

private:
    asio::awaitable<void> run(asio::ip::tcp::endpoint target);
    asio::awaitable<void> chat_loop();
    asio::awaitable<void> heartbeat_loop();
    void on_frame(const lpn::frame& f);
    void send_message(const google::protobuf::Message& m);
    void close();

    void on_login_res(const chat::login_res& res);
    void on_chat_res(const chat::chat_res& res);
    void on_chat_noti(const chat::chat_noti& noti);

    asio::io_context& io_;
    asio::ip::tcp::socket socket_;
    asio::steady_timer chat_timer_;
    asio::steady_timer heartbeat_timer_;
    int index_;
    std::chrono::milliseconds interval_;
    std::string name_;
    std::uint64_t lobby_sid_ = 0;
    bool logged_in_ = false;
    std::size_t chats_received_ = 0;
    std::uint32_t next_seq_ = 0;
    std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> pending_;
    std::vector<double> latencies_ms_;
    lpn::message_dispatcher<dummy_session> lobby_;
};
