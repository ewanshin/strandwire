#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <asio.hpp>

#include "DummyClient/client_options.h"
#include "chat.pb.h"
#include "wirecore/lpn/dispatcher.h"
#include "wirecore/lpn/frame.h"

// What the sessions of one run share: how many are ready or closed. It logs once when all are ready, and the first
// failures; the rest go to debug level, so that 1000 sessions of a stopped server do not write 1000 lines.
//
// 한 실행의 세션들이 함께 쓰는 것: 준비된 수와 닫힌 수. 모두 준비되면 한 번 로그하고, 실패는 처음 몇 개만 로그한다.
// 나머지는 debug 레벨로 보낸다. 멈춘 서버의 세션 1000개가 1000줄을 쓰지 않게 하기 위해서다.
class session_group
{
public:
    static constexpr std::size_t MAX_FAILURE_LINES = 5;

    // on_all_closed runs when the last session closes
    // on_all_closed는 마지막 세션이 닫힐 때 불린다
    session_group(std::size_t sessions, std::string ready_text, std::function<void()> on_all_closed);

    void ready();
    void closed();
    // logs why a session ends
    // 세션이 끝나는 이유를 로그한다
    void failure(const std::string& text);
    std::size_t closed_count() const noexcept
    {
        return closed_;
    }

private:
    std::size_t sessions_;
    // "logged in" or "opened their tunnel"
    // "logged in" 또는 "opened their tunnel"
    std::string ready_text_;
    std::function<void()> on_all_closed_;
    std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
    std::size_t ready_ = 0;
    std::size_t closed_ = 0;
    std::size_t failures_ = 0;
};

// One load-test connection. It binds --bind-ip if given, opens the LOBBY tunnel and then does what --mode says:
// idle only heartbeats; echo sends stamped DATA (`window` in flight, or one every `interval` when window is 0) and
// records the round trip of each of its own payloads that comes back; chat is below.
//
// 부하 테스트 연결 하나. --bind-ip가 있으면 bind하고 LOBBY 터널을 연 뒤 --mode대로 한다: idle은 하트비트만 보낸다.
// echo는 시각을 담은 DATA를 보내고(`window`개를 응답 대기, window가 0이면 `interval`마다 하나) 돌아온 자기
// 페이로드마다 왕복 시간을 기록한다. chat은 아래와 같다.
//
// chat with room_size above 0: joins room_of(index) once after login and chats there until the run ends. A failed
// join is retried after one interval.
//
// room_size가 0보다 큰 chat: 로그인한 뒤 room_of(index) 방에 한 번 들어가 실행이 끝날 때까지 거기서 채팅한다.
// 입장이 실패하면 한 주기 뒤에 다시 시도한다.
//
// chat: opens the LOBBY tunnel and logs in, then repeats: join a random room of
// 1..rooms, send chats_per_room chat lines one `interval` apart, leave. A full room is skipped for
// another after one interval. chats_per_room 0 stays in the first room; rooms 0 chats without
// joining, for servers that have no rooms. A NOOP heartbeat goes out
// every lpn::HEARTBEAT_INTERVAL. Each chat line ends with "#<seq>"; when the server echoes the line
// back, the round trip is recorded as a latency sample.
//
// chat: LOBBY 터널을 열고 로그인한 뒤 다음을 반복한다: 1..rooms 중 임의의 방에
// 들어가고, `interval` 간격으로 채팅 chats_per_room줄을 보내고, 나간다. 가득 찬 방은 한 주기 뒤 다른
// 방으로 넘어간다. chats_per_room이 0이면 첫 방에 머문다. rooms가 0이면 입장 없이 채팅한다. 방이 없는
// 서버를 위한 것이다. NOOP 하트비트는 lpn::HEARTBEAT_INTERVAL마다
// 나간다. 채팅 줄은 "#<seq>"로 끝나며, 서버가 그 줄을 되돌려 보내면 왕복 시간을 지연 표본으로 기록한다.
class dummy_session : public std::enable_shared_from_this<dummy_session>
{
public:
    // index is the player name "UserName<index>" and the sender index of echo payloads. group must outlive the session.
    // index는 플레이어 이름 "UserName<index>"와 echo 페이로드의 보낸 세션 index다. group은 세션보다 오래 살아야 한다.
    dummy_session(asio::io_context& io, int index, const client_options& options, session_group& group);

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
    std::size_t chats_sent() const noexcept
    {
        return chats_sent_;
    }
    // between the answer to a join and the answer to the leave
    // 입장의 답과 퇴장의 답 사이
    bool in_room() const noexcept
    {
        return in_room_;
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
    // echo, idle: the server answered CONNECT
    // echo, idle: 서버가 CONNECT에 답했다
    bool opened() const noexcept
    {
        return opened_;
    }
    // DATA payloads sent in echo mode
    // echo 모드에서 보낸 DATA 페이로드
    std::size_t sent() const noexcept
    {
        return sent_;
    }
    // non-empty DATA payloads received in echo and idle mode, others' included
    // echo와 idle 모드에서 받은 비어 있지 않은 DATA 페이로드. 남의 것도 센다
    std::size_t received() const noexcept
    {
        return received_;
    }
    // Round trips in milliseconds: chat_req sent -> own chat_noti received, or own echo payload sent -> received.
    // 왕복 시간(밀리초): chat_req 송신 -> 자기 chat_noti 수신, 또는 자기 echo 페이로드 송신 -> 수신.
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
    void on_frame(const wirecore::lpn::frame& f);
    // echo and idle: the tunnel opened / a DATA payload arrived
    // echo와 idle: 터널이 열렸다 / DATA 페이로드가 도착했다
    void on_open();
    void on_payload(std::span<const char> payload);
    void send_payload();
    asio::awaitable<void> send_loop();
    void send_message(const google::protobuf::Message& m);
    void close();

    void on_login_res(const chat::login_res& res);
    void on_chat_res(const chat::chat_res& res);
    void on_chat_noti(const chat::chat_noti& noti);
    void on_join_room_res(const chat::join_room_res& res);
    void on_leave_room_res(const chat::leave_room_res& res);
    void on_room_member_noti(const chat::room_member_noti& noti);

    asio::io_context& io_;
    session_group& group_;
    asio::ip::tcp::socket socket_;
    // paces chat lines, or the open-loop echo payloads
    // 채팅 줄, 또는 open-loop echo 페이로드의 간격을 잡는다
    asio::steady_timer chat_timer_;
    asio::steady_timer heartbeat_timer_;
    // request() waits on it; a reply handler cancels it
    // request()가 이것을 기다리고, 응답 핸들러가 취소한다
    asio::steady_timer reply_timer_;
    int index_;
    std::chrono::milliseconds interval_;
    int rooms_;
    int chats_per_room_;
    // the room of --room-size; 0 = random rooms
    // --room-size의 방. 0이면 임의의 방
    int fixed_room_;
    client_mode mode_;
    int window_;
    std::size_t payload_bytes_;
    std::optional<asio::ip::address> bind_address_;
    bool opened_ = false;
    std::size_t sent_ = 0;
    std::size_t received_ = 0;
    std::int32_t reply_error_ = 0;
    std::string name_;
    std::uint64_t lobby_sid_ = 0;
    bool logged_in_ = false;
    bool closed_ = false;
    bool in_room_ = false;
    std::size_t chats_sent_ = 0;
    std::size_t chats_received_ = 0;
    std::size_t rooms_joined_ = 0;
    std::size_t room_full_ = 0;
    std::size_t member_notis_ = 0;
    std::uint32_t next_seq_ = 0;
    std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> pending_;
    std::vector<double> latencies_ms_;
    wirecore::lpn::message_dispatcher<dummy_session> lobby_;
};
