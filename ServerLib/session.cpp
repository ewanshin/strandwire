#include "ServerLib/session.h"

#include <algorithm>
#include <system_error>
#include <vector>

#include "ServerLib/server_log.h"
#include "ServerLib/session_manager.h"
#include "ServerLib/shard.h"
#include "common/error_text.h"
#include "common/lpn/msgid.h"

// The socket arrives already on its shard's io_context (server::accept_loop accepted it there), so
// every asio completion for this session runs on that shard's thread from the first byte on.
// Constructed on the accepting thread; nothing here starts an operation.
//
// 소켓은 이미 자기 샤드의 io_context 위에서 온다 (server::accept_loop가 거기로 accept했다). 그래서 이
// 세션의 모든 asio 완료는 첫 바이트부터 그 샤드의 스레드에서 실행된다. accept하는 스레드에서
// 생성되며, 여기서는 어떤 작업도 시작하지 않는다.
session::session(socket_type socket, session_manager& manager, shard& home, const server_context& ctx)
    : socket_(std::move(socket)),
      manager_(manager),
      home_(home),
      ctx_(ctx),
      id_(manager.next_session_id()),
      last_recv_(std::chrono::steady_clock::now()),
      watchdog_timer_(socket_.get_executor()),
      retry_timer_(socket_.get_executor())
{
    std::error_code ec;
    // Chat packets are small and latency matters more than throughput: disable Nagle.
    // 채팅 패킷은 작고 처리량보다 지연이 중요하다. Nagle을 끈다.
    socket_.set_option(asio::ip::tcp::no_delay(true), ec);
    // fails if the peer already went away
    // 상대가 이미 떠났으면 실패한다
    const auto ep = socket_.remote_endpoint(ec);
    if (!ec)
        server_log.info("[session ", id_, "] connected from ", ep.address().to_string(), ":", ep.port());
}

// Two coroutines per session, both on the shard: the receive loop and the timeout watchdog. Each
// captures `self`, so the session stays alive at least until both have finished. Sending is not a
// coroutine: send() queues, and the shard's flush starts the write (start_write).
//
// 세션마다 코루틴 둘, 모두 샤드 위에서: 수신 루프와 타임아웃 워치독. 각각 `self`를 잡으므로 세션은
// 적어도 둘 다 끝날 때까지 살아 있다. 송신은 코루틴이 아니다: send()가 큐에 넣고, 샤드의 flush가
// 쓰기를 시작한다 (start_write).
void session::start()
{
    asio::co_spawn(
        executor(),
        [self = shared_from_this()]
        {
            return self->run();
        },
        asio::detached);
    asio::co_spawn(
        executor(),
        [self = shared_from_this()]
        {
            return self->watchdog();
        },
        asio::detached);
}

void session::set_player(std::int32_t player_id, std::string name)
{
    player_id_ = player_id;
    name_ = std::move(name);
}

bool session::tunnel_open(std::uint8_t tunnel_id) const noexcept
{
    return tunnel_id < tunnels_.size() && tunnels_[tunnel_id] != 0;
}

std::uint64_t session::tunnel_sid(std::uint8_t tunnel_id) const noexcept
{
    return tunnel_id < tunnels_.size() ? tunnels_[tunnel_id] : 0;
}

// Receive loop: one frame at a time until the connection ends. Every way out converges on close():
// a clean EOF, a socket error, a protocol violation thrown by read_frame/on_frame, or
// operation_aborted when close() itself cancelled the pending read.
//
// 수신 루프: 연결이 끝날 때까지 한 번에 프레임 하나. 모든 출구는 close()로 모인다.
// 깨끗한 EOF, 소켓 오류, read_frame/on_frame이 던진 프로토콜 위반, 또는 close() 자신이
// 대기 중인 read를 취소했을 때의 operation_aborted.
asio::awaitable<void> session::run()
{
    try
    {
        while (open_)
        {
            const lpn::frame f = co_await lpn::read_frame(socket_);
            last_recv_ = std::chrono::steady_clock::now();
            on_frame(f);
        }
    }
    catch (const std::system_error& e)
    {
        if (e.code() == asio::error::eof)
            close("eof");
        else if (e.code() == asio::error::operation_aborted)
            close("aborted");
        else
            // not e.code().message(): that is localized, non-UTF-8 text
            // e.code().message()는 쓰지 않는다. 지역화된, UTF-8이 아닌 텍스트다
            close(netsys::describe(e.code()));
    }
    catch (const std::exception& e)
    {
        close(e.what()); // lpn::protocol_error and anything else / lpn::protocol_error와 그 밖의 모든 것
    }
}

// Drops the connection when nothing has been received for ctx_.session_timeout.
// Any packet counts, which is why clients send a NOOP heartbeat every 3 seconds.
//
// ctx_.session_timeout 동안 아무것도 받지 못하면 연결을 끊는다.
// 어떤 패킷이든 센다. 그래서 클라이언트가 3초마다 NOOP 하트비트를 보낸다.
asio::awaitable<void> session::watchdog()
{
    // Poll at a quarter of the timeout: a silent connection is dropped at most 25% late, and no
    // timer has to be re-armed on every received packet.
    //
    // 타임아웃의 1/4마다 폴링한다. 조용한 연결은 기껏해야 25% 늦게 끊기고, 패킷을 받을 때마다
    // 타이머를 다시 걸 필요가 없다.
    const auto period = std::max(ctx_.session_timeout / 4, std::chrono::milliseconds(20));
    try
    {
        while (open_)
        {
            watchdog_timer_.expires_after(period);
            co_await watchdog_timer_.async_wait(asio::use_awaitable);
            if (open_ && std::chrono::steady_clock::now() - last_recv_ > ctx_.session_timeout)
                close("timeout");
        }
    }
    catch (const std::system_error&)
    {
        // timer cancelled by close()
        // close()가 타이머를 취소했다
    }
}

// First dispatch level: by packet type. Tunnel bookkeeping (CONNECT/DISCONNECT) is handled here;
// DATA goes on to the msgid dispatcher of the tunnel's service.
//
// 첫 번째 디스패치 단계: 패킷 type으로. 터널 관리(CONNECT/DISCONNECT)는 여기서 처리한다.
// DATA는 그 터널 서비스의 msgid 디스패처로 넘어간다.
void session::on_frame(const lpn::frame& f)
{
    switch (f.type)
    {
    case lpn::packet_type::connect:
        on_connect(f.tunnel_id(), f.server_sid);
        break;
    case lpn::packet_type::disconnect:
        on_disconnect(f.tunnel_id(), f.server_sid);
        break;
    case lpn::packet_type::data:
        on_data(f);
        break;
    case lpn::packet_type::heartbeat:
        on_heartbeat(f);
        break;
    default:
        // failed / shift are server-to-client. Unknown packet types are ignored, not fatal:
        // new type_ values are the extension point.
        //
        // failed / shift는 서버에서 클라이언트로 가는 것이다. 모르는 패킷 type은 치명적이지 않고 무시한다.
        // 새 type_ 값이 확장 지점이다.
        server_log.warn("[session ", id_, "] ignored packet type ",
                        static_cast<int>(static_cast<std::uint8_t>(f.type)));
        break;
    }
}

// Heartbeats carry no sid and need no tunnel. The reply mirrors the request; run() already
// refreshed last_recv_, which is the heartbeat's real purpose.
//
// 하트비트는 sid가 없고 터널도 필요 없다. 응답은 요청을 그대로 비춘다. run()이 이미 last_recv_를
// 갱신했고, 그것이 하트비트의 진짜 목적이다.
void session::on_heartbeat(const lpn::frame& f)
{
    switch (static_cast<lpn::heartbeat_command>(f.param))
    {
    case lpn::heartbeat_command::noop_req:
        send_frame(lpn::make_heartbeat(lpn::heartbeat_command::noop_res));
        break;
    case lpn::heartbeat_command::ping_req:
        send_frame(lpn::make_heartbeat(lpn::heartbeat_command::ping_res));
        break;
    default:
        break; // responses and unknown opcodes need no reply / 응답과 모르는 opcode에는 답하지 않는다
    }
}

void session::on_disconnect(std::uint8_t tunnel_id, std::uint64_t server_sid)
{
    // Valid only for the sid the tunnel is bound to, so a stale DISCONNECT cannot close a rebound tunnel.
    // 터널이 바인딩된 sid에만 유효하다. 그래서 오래된 DISCONNECT가 다시 바인딩된 터널을 닫을 수 없다.
    if (tunnels_[tunnel_id] != 0 && tunnels_[tunnel_id] == server_sid)
    {
        tunnels_[tunnel_id] = 0;
        // rooms belong to the LOBBY service: closing its tunnel leaves the room
        // 방은 LOBBY 서비스의 것이다. 그 터널을 닫으면 방에서 나간다
        if (tunnel_id == static_cast<std::uint8_t>(lpn::tunnel::lobby))
        {
            ++lobby_epoch_;
            manager_.leave_room(*this);
        }
        send_frame(lpn::make_tunnel(tunnel_id, lpn::packet_type::disconnect, server_sid));
        server_log.info("[session ", id_, "] tunnel ", static_cast<int>(tunnel_id), " closed");
    }
    else
    {
        server_log.warn("[session ", id_, "] disconnect ignored: tunnel ", static_cast<int>(tunnel_id),
                        " is not bound to ", lpn::sid::from_value(server_sid).to_string());
    }
}

// CONNECT: the client asks to bind a tunnel to a server. The reply carries the sid actually bound
// (this server's own), which the client must use in its DATA packets from then on.
//
// CONNECT: 클라이언트가 터널을 서버에 바인딩해 달라고 요청한다. 응답은 실제로 바인딩된 sid
// (이 서버 자신의 것)를 담는다. 클라이언트는 그때부터 DATA 패킷에 그 sid를 써야 한다.
void session::on_connect(std::uint8_t tunnel_id, std::uint64_t requested_sid)
{
    const lpn::sid requested = lpn::sid::from_value(requested_sid);
    const lpn::sid& mine = ctx_.server_sid;

    // This process serves exactly one server type. Accept an anycast request for that type,
    // or a request that names this instance exactly.
    //
    // 이 프로세스는 정확히 한 서버 type을 서비스한다. 그 type의 anycast 요청, 또는 이 인스턴스를
    // 정확히 지목한 요청을 받아들인다.
    const bool right_tunnel = (tunnel_id == mine.type) && (requested.type == mine.type);
    const bool right_instance = requested.is_anycast() || requested == mine;
    if (!right_tunnel || !right_instance)
    {
        server_log.warn("[session ", id_, "] connect refused: tunnel ", static_cast<int>(tunnel_id), " sid ",
                        requested.to_string());
        send_frame(lpn::make_tunnel(tunnel_id, lpn::packet_type::failed, requested_sid));
        return;
    }

    tunnels_[tunnel_id] = mine.value(); // re-connect simply rebinds / 다시 CONNECT하면 그냥 다시 바인딩한다
    send_frame(lpn::make_tunnel(tunnel_id, lpn::packet_type::connect, mine.value()));
    server_log.info("[session ", id_, "] tunnel ", static_cast<int>(tunnel_id), " open -> ", mine.to_string());
}

// DATA: the message itself. Routing is by the tunnel table, the msgid picks the handler.
// The decoder already guaranteed tunnel_id() < TUNNEL_COUNT, so indexing tunnels_ is safe.
//
// DATA: 메시지 자체. 라우팅은 터널 표로, 핸들러는 msgid로 고른다.
// 디코더가 이미 tunnel_id() < TUNNEL_COUNT를 보장했으므로 tunnels_ 인덱싱은 안전하다.
void session::on_data(const lpn::frame& f)
{
    const std::uint8_t t = f.tunnel_id();
    if (tunnels_[t] == 0)
    {
        // Tell the client instead of dropping silently, so it can reopen the tunnel.
        // 조용히 버리지 않고 클라이언트에 알린다. 그래야 터널을 다시 열 수 있다.
        server_log.warn("[session ", id_, "] data on closed tunnel ", static_cast<int>(t));
        send_frame(lpn::make_tunnel(t, lpn::packet_type::failed, f.server_sid));
        return;
    }
    if (f.server_sid != tunnels_[t])
    {
        // Logged but still routed by the table: the tunnel table is the source of truth.
        // 로그만 남기고 표대로 라우팅한다. 터널 표가 기준이다.
        server_log.warn("[session ", id_, "] sid mismatch on tunnel ", static_cast<int>(t), ": packet ",
                        lpn::sid::from_value(f.server_sid).to_string(), ", bound ",
                        lpn::sid::from_value(tunnels_[t]).to_string());
    }
    if (f.payload.empty())
        return; // zero-length DATA is a liveness refresh / 길이 0인 DATA는 생존 갱신이다

    // The only tunnel that can be open is the one this server serves: LOBBY.
    // 열릴 수 있는 터널은 이 서버가 서비스하는 것뿐이다: LOBBY.
    std::uint32_t msgid = 0;
    const lpn::dispatch_result r = ctx_.lobby.dispatch(*this, f.payload, &msgid);
    switch (r)
    {
    case lpn::dispatch_result::ok:
        break;
    // A message this server does not know, or one missing a required field, is the client's
    // problem, not a broken stream: drop it and keep the connection.
    //
    // 이 서버가 모르는 메시지나 required 필드가 빠진 메시지는 클라이언트의 문제이지 스트림이
    // 깨진 것이 아니다. 버리고 연결은 유지한다.
    case lpn::dispatch_result::unknown_msgid:
    case lpn::dispatch_result::not_initialized:
        server_log.warn("[session ", id_, "] dropped message: ", lpn::to_string(r), " msgid=", msgid, ' ',
                        ctx_.lobby.name_of(msgid));
        break;
    // Bytes that do not even parse mean the stream is corrupt or the peer is not our client.
    // 파싱조차 안 되는 바이트는 스트림이 손상됐거나 상대가 우리 클라이언트가 아니라는 뜻이다.
    case lpn::dispatch_result::too_short:
    case lpn::dispatch_result::parse_error:
        close(std::string("malformed message: ") + lpn::to_string(r));
        break;
    }
}

// Encodes once and hands the bytes to the queue. For a reply to one session; broadcasts encode
// once in the caller and share the buffer (session_manager::room_send).
//
// 한 번 인코딩해서 바이트를 큐에 넘긴다. 한 세션에 대한 응답용이다. 브로드캐스트는 호출자가
// 한 번 인코딩해서 버퍼를 공유한다 (session_manager::room_send).
void session::send_frame(const lpn::frame& f)
{
    send(lpn::make_shared_buffer(f));
}

// Wraps a protobuf message in a DATA packet on tunnel t, using the sid the tunnel is bound to.
// protobuf 메시지를 터널 t의 DATA 패킷으로 감싼다. 터널에 바인딩된 sid를 쓴다.
bool session::send_message(lpn::tunnel t, const google::protobuf::Message& msg)
{
    const auto tunnel_id = static_cast<std::uint8_t>(t);
    if (!tunnel_open(tunnel_id))
        return false;
    send_frame(lpn::make_tunnel(tunnel_id, lpn::packet_type::data, tunnels_[tunnel_id], lpn::encode_message(msg)));
    return true;
}

// Queue a packet for sending. Writes are serialised through the queue because asio allows only
// one async_write in flight per socket. The write does not start here: the session joins the
// shard's flush list, so every frame queued before the flush runs goes out in one write.
//
// 패킷을 송신 큐에 넣는다. asio는 소켓당 async_write를 하나만 허용하므로 쓰기는 큐로 직렬화한다.
// 쓰기는 여기서 시작하지 않는다: 세션이 샤드의 flush 목록에 들어가고, flush가 돌기 전에 쌓인 모든
// 프레임이 쓰기 한 번으로 나간다.
void session::send(lpn::shared_buffer buf)
{
    if (!open_)
        return;
    // A client that cannot keep up with what it is sent (a slow reader in a busy broadcast) would
    // otherwise grow the queue without bound. Drop it instead. A full queue with no write in flight only
    // means the flush has not run yet: it is posted behind the handlers already queued, and a burst of
    // broadcasts in one shard can fill the queue first. Write now, and drop the client only if the
    // queue is still full, that is if its socket has no room.
    //
    // 받는 속도를 따라오지 못하는 클라이언트(바쁜 브로드캐스트의 느린 수신자)는 그냥 두면 큐를
    // 한없이 키운다. 대신 끊는다. 진행 중인 쓰기가 없는데 큐가 찼다면 flush가 아직 돌지 않았을 뿐이다.
    // flush는 이미 쌓인 핸들러들 뒤에 post되므로, 한 샤드에 브로드캐스트가 몰리면 큐가 먼저 찰 수 있다.
    // 지금 쓰고, 그래도 큐가 차 있으면(소켓에 자리가 없으면) 끊는다.
    const auto full = [&]
    {
        return queued_bytes_ + buf->size() > MAX_SEND_QUEUE_BYTES || send_queue_.size() >= MAX_SEND_QUEUE_FRAMES;
    };
    if (full() && !writing_)
    {
        start_write();
        if (!open_)
            return;
    }
    if (full())
    {
        close("send queue overflow");
        return;
    }
    queued_bytes_ += buf->size();
    send_queue_.push_back(std::move(buf));
    // While a write is in flight its completion picks the new frame up; otherwise wait for the flush.
    // 쓰기가 진행 중이면 그 완료가 새 프레임을 가져간다. 아니면 flush를 기다린다.
    if (!writing_ && !flush_pending_)
    {
        flush_pending_ = true;
        home_.want_flush(shared_from_this());
    }
}

void session::flush()
{
    flush_pending_ = false;
    if (open_ && !writing_ && !send_queue_.empty())
        start_write();
}

// Takes up to MAX_WRITE_BATCH queued frames and writes them in one async_write (one writev). One
// write per frame made the send() system call the largest cost in a busy broadcast (48% of server
// CPU in a profile). Frames in flight are out of the queue, so they do not count against the
// queue limits; batch_ owns them until the write completes, because close() may clear the queue
// meanwhile.
//
// Writing right inside send() instead of at the flush was tried: the sending thread then wrote to
// every recipient itself, one frame per write, and the server delivered half as much.
//
// 큐에서 최대 MAX_WRITE_BATCH 프레임을 꺼내 async_write 한 번(writev 한 번)으로 쓴다. 프레임마다
// 쓰기 한 번이면 바쁜 브로드캐스트에서 send() 시스템 콜이 가장 큰 비용이었다 (프로파일에서 서버
// CPU의 48%). 전송 중인 프레임은 큐 밖에 있어 큐 한도에 세지 않는다. close()가 그 사이에
// 큐를 비울 수 있으므로 쓰기가 끝날 때까지 batch_가 그것을 소유한다.
//
// flush 대신 send() 안에서 바로 쓰는 방법도 시도했다. 그러자 보낸 스레드가 모든 수신자에게 직접,
// 쓰기 한 번에 프레임 하나씩 썼고, 서버가 전달한 양은 절반이었다.
void session::start_write()
{
    writing_ = true;
    batch_.clear();
    views_.clear();
    while (!send_queue_.empty() && batch_.size() < MAX_WRITE_BATCH)
    {
        queued_bytes_ -= send_queue_.front()->size();
        batch_.push_back(std::move(send_queue_.front()));
        send_queue_.pop_front();
    }
    for (const auto& b : batch_)
        views_.push_back(asio::buffer(*b));
    write_views();
}

void session::write_views()
{
    // A write to a socket with room in its buffer finishes inside the call. By default asio then
    // posts the completion; the immediate executor runs on_write() right here instead. Recursion
    // stays shallow: nothing else runs on this thread meanwhile, so it ends within
    // MAX_SEND_QUEUE_FRAMES / MAX_WRITE_BATCH writes. A retry starts from the timer, not from here.
    //
    // 소켓 버퍼에 자리가 있으면 쓰기는 호출 안에서 끝난다. asio는 기본적으로 그 완료를 post한다.
    // 즉시 완료 실행기는 대신 on_write()를 이 자리에서 실행한다. 재귀는 얕다: 그동안 이 스레드에서
    // 다른 것이 돌지 않으므로 MAX_SEND_QUEUE_FRAMES / MAX_WRITE_BATCH번 쓰기 안에 끝난다. 재시도는 여기가
    // 아니라 타이머에서 시작한다.
    asio::async_write(socket_, views_,
                      asio::bind_immediate_executor(executor(),
                                                    [self = shared_from_this()](std::error_code ec, std::size_t n)
                                                    {
                                                        self->on_write(ec, n);
                                                    }));
}

void session::on_write(std::error_code ec, std::size_t written)
{
    writing_ = false;
    // ENOBUFS is a shortage of kernel memory, not a broken connection, and asio has no readiness
    // event to wait for, so the session waits itself.
    //
    // ENOBUFS는 연결이 깨진 것이 아니라 커널 메모리가 모자란 것이다. asio에는 기다릴 준비 완료
    // 이벤트가 없으므로 세션이 직접 기다린다.
    if (ec == asio::error::no_buffer_space && open_)
    {
        retry_write(written);
        return;
    }
    if (ec)
    {
        // aborted = close() cancelled the write
        // aborted = close()가 쓰기를 취소했다
        if (ec != asio::error::operation_aborted)
            close(netsys::describe(ec));
        return;
    }
    retry_since_.reset();
    // Frames queued while the write was in flight have waited long enough: write them now.
    // 쓰기가 진행되는 동안 쌓인 프레임은 충분히 기다렸다. 지금 쓴다.
    if (open_ && !send_queue_.empty())
        start_write();
}

void session::retry_write(std::size_t written)
{
    // The failed write may have sent part of the batch. Sending those bytes again would corrupt the
    // stream, so drop them from the views and keep only the rest.
    //
    // 실패한 쓰기가 묶음의 일부를 이미 보냈을 수 있다. 그 바이트를 다시 보내면 스트림이 깨지므로
    // 뷰에서 빼고 나머지만 남긴다.
    auto done = views_.begin();
    while (done != views_.end() && written >= done->size())
    {
        written -= done->size();
        ++done;
    }
    views_.erase(views_.begin(), done);
    if (written > 0)
        views_.front() += written;
    if (views_.empty())
    {
        on_write({}, 0);
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (!retry_since_)
    {
        retry_since_ = now;
        server_log.debug("[session ", id_, "] write: no buffer space, retrying");
    }
    else if (now - *retry_since_ > WRITE_RETRY_LIMIT)
    {
        close("no buffer space");
        return;
    }

    // Until the retry runs, send() only queues and flush() does nothing.
    // 재시도가 돌 때까지 send()는 큐에 넣기만 하고 flush()는 아무것도 하지 않는다.
    writing_ = true;
    retry_timer_.expires_after(WRITE_RETRY_DELAY);
    retry_timer_.async_wait(
        [self = shared_from_this()](std::error_code ec)
        {
            // cancelled = close()
            // 취소됨 = close()
            if (!ec && self->open_)
                self->write_views();
        });
}

// Tears the connection down exactly once. Cancelling the socket and the timers makes the pending
// async operations of run(), watchdog(), a write in flight and a write retry complete with
// operation_aborted, so they end and release their `self` references; removing the shard's map entry
// releases the last one. The tunnel table is cleared so a late DATA cannot be routed.
//
// 연결을 정확히 한 번 내린다. 소켓과 타이머들을 취소하면 run(), watchdog(), 진행 중인 쓰기, 쓰기 재시도의
// 대기 중인 비동기 작업이 operation_aborted로 완료되고, 그것들이 끝나며 `self` 참조를 놓는다. 샤드의 맵 항목을
// 지우면 마지막 참조가 풀린다. 늦게 온 DATA가 라우팅되지 않도록 터널 표를 비운다.
void session::set_room(room_status status, std::int32_t room_id, lpn::shared_buffer left_noti)
{
    if (status == room_status::joining)
        ++join_ticket_;
    room_status_ = status;
    room_id_ = room_id;
    room_left_noti_ = std::move(left_noti);
}

void session::close(std::string_view reason)
{
    if (!open_)
        return;
    open_ = false;

    std::error_code ec;
    watchdog_timer_.cancel();
    retry_timer_.cancel();
    socket_.shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    socket_.close(ec);
    send_queue_.clear();
    queued_bytes_ = 0;
    tunnels_.fill(0);
    ++lobby_epoch_;
    manager_.leave_room(*this);
    home_.remove(id_);
    server_log.info("[session ", id_, "] closed: ", reason);
}
