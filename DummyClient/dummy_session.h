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

// One load-test connection: opens the LOBBY tunnel and logs in, then repeats: join a random room of
// 1..rooms, send chats_per_room chat lines one `interval` apart, leave. A full room is skipped for
// another after one interval. chats_per_room 0 stays in the first room; rooms 0 chats without
// joining, for servers that have no rooms (bench/). A NOOP heartbeat goes out
// every lpn::HEARTBEAT_INTERVAL. Each chat line ends with "#<seq>"; when the server echoes the line
// back, the round trip is recorded as a latency sample.
//
// 부하 테스트 연결 하나: LOBBY 터널을 열고 로그인한 뒤 다음을 반복한다: 1..rooms 중 임의의 방에
// 들어가고, `interval` 간격으로 채팅 chats_per_room줄을 보내고, 나간다. 가득 찬 방은 한 주기 뒤 다른
// 방으로 넘어간다. chats_per_room이 0이면 첫 방에 머문다. rooms가 0이면 입장 없이 채팅한다. 방이 없는
// 서버(bench/)를 위한 것이다. NOOP 하트비트는 lpn::HEARTBEAT_INTERVAL마다
// 나간다. 채팅 줄은 "#<seq>"로 끝나며, 서버가 그 줄을 되돌려 보내면 왕복 시간을 지연 표본으로 기록한다.
class dummy_session : public std::enable_shared_from_this<dummy_session>
{
public:
    dummy_session(asio::io_context& io, int index, std::chrono::milliseconds interval, int rooms, int chats_per_room);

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
    std::size_t rooms_joined() const noexcept
    {
        return rooms_joined_;
    }
    // joins answered ROOM_FULL
    // ROOM_FULL을 받은 입장
    std::size_t room_full() const noexcept
    {
        return room_full_;
    }
    std::size_t member_notis() const noexcept
    {
        return member_notis_;
    }
    // Round trips in milliseconds: chat_req sent -> own chat_noti received.
    // 왕복 시간(밀리초): chat_req 송신 -> 자기 chat_noti 수신.
    const std::vector<double>& latencies_ms() const noexcept
    {
        return latencies_ms_;
    }

private:
    asio::awaitable<void> run(asio::ip::tcp::endpoint target);
    asio::awaitable<void> room_loop();
    // sends m and waits for its reply; false if the session closed meanwhile
    // m을 보내고 응답을 기다린다. 그 사이 세션이 닫혔으면 false
    asio::awaitable<bool> request(const google::protobuf::Message& m);
    asio::awaitable<void> heartbeat_loop();
    void on_frame(const lpn::frame& f);
    void send_message(const google::protobuf::Message& m);
    void close();

    void on_login_res(const chat::login_res& res);
    void on_chat_res(const chat::chat_res& res);
    void on_chat_noti(const chat::chat_noti& noti);
    void on_join_room_res(const chat::join_room_res& res);
    void on_leave_room_res(const chat::leave_room_res& res);
    void on_room_member_noti(const chat::room_member_noti& noti);

    asio::io_context& io_;
    asio::ip::tcp::socket socket_;
    asio::steady_timer chat_timer_;
    asio::steady_timer heartbeat_timer_;
    // request() waits on it; a reply handler cancels it
    // request()가 이것을 기다리고, 응답 핸들러가 취소한다
    asio::steady_timer reply_timer_;
    int index_;
    std::chrono::milliseconds interval_;
    int rooms_;
    int chats_per_room_;
    std::int32_t reply_error_ = 0;
    std::string name_;
    std::uint64_t lobby_sid_ = 0;
    bool logged_in_ = false;
    std::size_t chats_received_ = 0;
    std::size_t rooms_joined_ = 0;
    std::size_t room_full_ = 0;
    std::size_t member_notis_ = 0;
    std::uint32_t next_seq_ = 0;
    std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> pending_;
    std::vector<double> latencies_ms_;
    lpn::message_dispatcher<dummy_session> lobby_;
};
