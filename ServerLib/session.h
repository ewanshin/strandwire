#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <asio.hpp>
#include <google/protobuf/message.h>

#include "common/lpn/dispatcher.h"
#include "common/lpn/frame.h"
#include "common/lpn/frame_io.h"
#include "common/lpn/sid.h"
#include "common/lpn/wire.h"
#include "common/server_define.h"

class session;
class session_manager;
class shard;

// What every session needs to know about the server it belongs to. Owned by `server`.
// 모든 세션이 자신이 속한 서버에 대해 알아야 하는 것. `server`가 소유한다.
struct server_context
{
    // this server's own sid (its type is the tunnel it serves)
    // 이 서버 자신의 sid (type이 이 서버가 서비스하는 터널이다)
    lpn::sid server_sid;
    // drop a connection after this long without any packet
    // 이 시간 동안 패킷이 하나도 없으면 연결을 끊는다
    std::chrono::milliseconds session_timeout;
    std::size_t max_room_members;           // a join above it gets ROOM_FULL / 넘는 입장은 ROOM_FULL을 받는다
    lpn::message_dispatcher<session> lobby; // handlers for the LOBBY tunnel / LOBBY 터널의 핸들러
};

// One TCP connection. It lives on one shard (home()) for its whole life, and every member is
// touched only on that shard's thread.
// The server plays gateway and backend in one process, so the session also keeps the
// per-connection tunnel table a separate gateway would keep.
//
// TCP 연결 하나. 평생 샤드 하나(home())에 살고, 모든 멤버는 그 샤드의 스레드에서만 만진다.
// 서버가 한 프로세스에서 게이트웨이와 백엔드를 겸하므로, 별도 게이트웨이가 가질 연결별
// 터널 표도 세션이 가진다.
class session : public std::enable_shared_from_this<session>
{
public:
    using executor_type = asio::io_context::executor_type;
    using socket_type = asio::basic_stream_socket<asio::ip::tcp, executor_type>;

    // A session whose queue would pass MAX_SEND_QUEUE_BYTES is closed (a slow reader). Bytes, not frames: a burst of
    // small broadcasts must not close a client that reads, and memory is what the limit protects.
    // MAX_SEND_QUEUE_FRAMES only bounds the recursion of writes that complete inside the call
    // (MAX_SEND_QUEUE_FRAMES / MAX_WRITE_BATCH = 64 levels); 1 MiB of 256-byte chat frames is 4096.
    //
    // 큐가 MAX_SEND_QUEUE_BYTES를 넘게 될 세션은 닫는다(느린 수신자). 프레임이 아니라 바이트다: 작은 브로드캐스트가
    // 몰려도 읽고 있는 클라이언트를 닫으면 안 되고, 한도가 지키는 것은 메모리다. MAX_SEND_QUEUE_FRAMES는 호출 안에서
    // 끝나는 쓰기의 재귀만 제한한다(MAX_SEND_QUEUE_FRAMES / MAX_WRITE_BATCH = 64단계). 256바이트 채팅 프레임으로
    // 1 MiB는 4096개다.
    static constexpr std::size_t MAX_SEND_QUEUE_BYTES = 1024 * 1024;
    static constexpr std::size_t MAX_SEND_QUEUE_FRAMES = 4096;
    // Most frames one async_write takes from the queue. 64 is the most buffers asio passes to one
    // writev/WSASend, so a larger batch would be split anyway.
    //
    // async_write 한 번이 큐에서 꺼내는 최대 프레임 수. 64는 asio가 writev/WSASend 한 번에 넘기는
    // 최대 버퍼 수이므로, 더 크게 잡아도 어차피 나뉜다.
    static constexpr std::size_t MAX_WRITE_BATCH = 64;
    // A write that fails with no_buffer_space (ENOBUFS: the kernel has no memory for socket data,
    // seen on macOS loopback under load) is tried again after WRITE_RETRY_DELAY. The session closes
    // when it still fails WRITE_RETRY_LIMIT after the first failure.
    //
    // no_buffer_space(ENOBUFS: 커널에 소켓 데이터를 담을 메모리가 없다. 부하 중인 macOS loopback에서
    // 보였다)로 실패한 쓰기는 WRITE_RETRY_DELAY 뒤에 다시 시도한다. 첫 실패부터 WRITE_RETRY_LIMIT가
    // 지나도 실패하면 세션을 닫는다.
    static constexpr std::chrono::milliseconds WRITE_RETRY_DELAY{10};
    static constexpr std::chrono::milliseconds WRITE_RETRY_LIMIT{1000};

    // socket must already run on home's io_context
    // socket은 이미 home의 io_context 위에 있어야 한다
    session(socket_type socket, session_manager& manager, shard& home, const server_context& ctx);

    // Spawns the receive loop and the timeout watchdog. Call once, on the shard, after it registered it.
    // 수신 루프와 타임아웃 워치독을 띄운다. 샤드가 등록한 뒤 샤드에서 한 번만 호출한다.
    void start();

    // Shard thread only. Queues an encoded packet for the shard's next flush; disconnects on queue overflow.
    // 샤드 스레드 전용. 인코딩된 패킷을 샤드의 다음 flush를 위해 큐에 넣는다. 큐가 넘치면 연결을 끊는다.
    void send(lpn::shared_buffer buf);
    // Shard thread only. Encodes and queues one frame.
    // 샤드 스레드 전용. 프레임 하나를 인코딩해 큐에 넣는다.
    void send_frame(const lpn::frame& f);
    // Shard thread only. Sends msg as DATA on an open tunnel. Returns false if the tunnel is closed.
    // 샤드 스레드 전용. 열린 터널로 msg를 DATA로 보낸다. 터널이 닫혀 있으면 false를 돌려준다.
    bool send_message(lpn::tunnel t, const google::protobuf::Message& msg);
    // Shard thread only. Idempotent.
    // 샤드 스레드 전용. 멱등이다.
    void close(std::string_view reason);
    // Shard thread only, called by shard::flush(): starts writing what is queued.
    // 샤드 스레드 전용, shard::flush()가 부른다: 큐에 쌓인 것을 쓰기 시작한다.
    void flush();

    // the executor of home()'s io_context
    // home()의 io_context의 executor
    executor_type executor()
    {
        return socket_.get_executor();
    }
    shard& home() noexcept
    {
        return home_;
    }
    std::uint32_t id() const noexcept
    {
        return id_;
    }
    bool is_open() const noexcept
    {
        return open_;
    }

    // names the current binding of the LOBBY tunnel: new when it is disconnected or the session closes. An answer
    // gathered for an earlier one is dropped.
    //
    // LOBBY 터널의 지금 바인딩을 가리킨다. 터널이 DISCONNECT되거나 세션이 닫히면 새로 바뀐다. 이전 바인딩을 위해 모은
    // 답은 버린다.
    std::uint64_t lobby_epoch() const noexcept
    {
        return lobby_epoch_;
    }

    // Tunnel table: tunnel id -> bound server sid, 0 = closed.
    // 터널 표: 터널 id -> 바인딩된 서버 sid, 0 = 닫힘.
    bool tunnel_open(std::uint8_t tunnel_id) const noexcept;
    std::uint64_t tunnel_sid(std::uint8_t tunnel_id) const noexcept;

    bool logged_in() const noexcept
    {
        return player_id_ != INVALID_ID;
    }
    std::int32_t player_id() const noexcept
    {
        return player_id_;
    }
    const std::string& name() const noexcept
    {
        return name_;
    }
    void set_player(std::int32_t player_id, std::string name);

    session_manager& manager() noexcept
    {
        return manager_;
    }
    const server_context& context() const noexcept
    {
        return ctx_;
    }

    // Chat room. Changed only by session_manager (join_room, leave_room); a closing session, or one whose LOBBY
    // tunnel is disconnected, leaves its room.
    // 채팅방. session_manager(join_room, leave_room)만 바꾼다. 닫히는 세션과 LOBBY 터널이 DISCONNECT된 세션은 방에서
    // 나간다.
    enum class room_status
    {
        none,
        joining, // join_room_req sent to the owner, no answer yet / 맡은 샤드에 입장을 보냈고 아직 답이 없다
        joined,
    };
    room_status room() const noexcept
    {
        return room_status_;
    }
    std::int32_t room_id() const noexcept
    {
        return room_id_;
    }
    // what the other members get when this session leaves
    // 이 세션이 나갈 때 다른 멤버들이 받는 것
    const lpn::shared_buffer& room_left_noti() const noexcept
    {
        return room_left_noti_;
    }
    void set_room(room_status status, std::int32_t room_id, lpn::shared_buffer left_noti);
    // names the last join started, so the answer to an abandoned one is told apart
    // 마지막으로 시작한 입장을 가리킨다. 그래서 버린 입장의 답을 구별한다
    std::uint64_t join_ticket() const noexcept
    {
        return join_ticket_;
    }

private:
    // receive loop: read_frame -> on_frame until closed
    // 수신 루프: 닫힐 때까지 read_frame -> on_frame
    asio::awaitable<void> run();
    // writes up to MAX_WRITE_BATCH queued frames in one async_write; no write may be in flight
    // 큐의 프레임을 async_write 한 번에 최대 MAX_WRITE_BATCH개 쓴다. 진행 중인 쓰기가 없어야 한다
    void start_write();
    // one async_write of views_; completes in on_write()
    // views_를 async_write 한 번으로 쓴다. on_write()에서 완료된다
    void write_views();
    // completion of write_views(): retries on no_buffer_space, closes on any other error, else writes
    // what was queued meanwhile
    //
    // write_views()의 완료: no_buffer_space면 재시도하고, 다른 오류면 닫고, 아니면 그 사이에 쌓인 것을 쓴다
    void on_write(std::error_code ec, std::size_t written);
    // drops the bytes already written from views_ and writes the rest after WRITE_RETRY_DELAY
    // 이미 쓴 바이트를 views_에서 빼고, 나머지를 WRITE_RETRY_DELAY 뒤에 쓴다
    void retry_write(std::size_t written);
    // closes the session after session_timeout without input
    // session_timeout 동안 입력이 없으면 세션을 닫는다
    asio::awaitable<void> watchdog();

    void on_frame(const lpn::frame& f);
    void on_heartbeat(const lpn::frame& f);
    void on_connect(std::uint8_t tunnel_id, std::uint64_t requested_sid);
    void on_disconnect(std::uint8_t tunnel_id, std::uint64_t server_sid);
    void on_data(const lpn::frame& f);

    // its executor is home_'s io_context
    // executor가 home_의 io_context이다
    socket_type socket_;
    // shards and shared counters; only touched through its thread-safe methods
    // 샤드들과 공유 카운터. 스레드 안전한 메서드로만 만진다
    session_manager& manager_;
    // the shard this session lives on
    // 이 세션이 사는 샤드
    shard& home_;
    // shared, read-only server settings and handler table
    // 공유하는 읽기 전용 서버 설정과 핸들러 표
    const server_context& ctx_;
    std::uint32_t id_; // connection number, for logs / 연결 번호, 로그용
    // INVALID_ID until login_req succeeds
    // login_req가 성공할 때까지 INVALID_ID
    std::int32_t player_id_ = INVALID_ID;
    // player name from login_req, UTF-8
    // login_req에서 받은 플레이어 이름, UTF-8
    std::string name_;
    room_status room_status_ = room_status::none;
    std::int32_t room_id_ = 0;
    lpn::shared_buffer room_left_noti_;
    std::uint64_t join_ticket_ = 0;
    std::uint64_t lobby_epoch_ = 0;
    // cleared by close(); every loop checks it
    // close()가 지운다. 모든 루프가 이 값을 확인한다
    bool open_ = true;
    // tunnel id -> bound sid, 0 = closed
    // 터널 id -> 바인딩된 sid, 0 = 닫힘
    std::array<std::uint64_t, lpn::TUNNEL_COUNT> tunnels_{};
    // refreshed by every received frame
    // 수신한 프레임마다 갱신한다
    std::chrono::steady_clock::time_point last_recv_;
    // drives watchdog(); cancelled by close()
    // watchdog()을 움직인다. close()가 취소한다
    asio::steady_timer watchdog_timer_;
    // encoded packets waiting for the next write
    // 다음 쓰기를 기다리는 인코딩된 패킷
    std::deque<lpn::shared_buffer> send_queue_;
    // total size of the frames in send_queue_
    // send_queue_에 있는 프레임 크기의 합
    std::size_t queued_bytes_ = 0;
    // an async_write is in flight
    // async_write가 진행 중이다
    bool writing_ = false;
    // on the shard's flush list
    // 샤드의 flush 목록에 있다
    bool flush_pending_ = false;
    // the frames in flight, owned until the write completes, and the views into them
    // 전송 중인 프레임. 쓰기가 끝날 때까지 소유한다. 그리고 그 안을 가리키는 뷰
    std::vector<lpn::shared_buffer> batch_;
    std::vector<asio::const_buffer> views_;
    // waits WRITE_RETRY_DELAY before a retried write; cancelled by close()
    // 재시도하는 쓰기 전에 WRITE_RETRY_DELAY를 기다린다. close()가 취소한다
    asio::steady_timer retry_timer_;
    // when the current run of no_buffer_space failures began; empty when the last write succeeded
    // 지금 이어지는 no_buffer_space 실패가 시작된 시각. 마지막 쓰기가 성공했으면 비어 있다
    std::optional<std::chrono::steady_clock::time_point> retry_since_;
};
