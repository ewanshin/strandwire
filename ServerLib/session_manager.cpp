#include "ServerLib/session_manager.h"

#include <algorithm>

#include "ServerLib/session.h"

session_manager::session_manager(unsigned shard_count)
{
    shard_count = std::max(1u, shard_count);
    shards_.reserve(shard_count);
    for (unsigned i = 0; i < shard_count; ++i)
        shards_.push_back(std::make_unique<shard>(live_));
}

// Counted here, on the accepting thread, so the max_sessions check sees a session the moment it is
// accepted. Registration and start() run on the session's shard, in that order, so a session that
// closes at once still finds itself in the map. The posts reach a shard in the order they were made,
// so a close_all() made after this add() closes this session too.
//
// accept하는 스레드인 여기서 센다. 그래서 max_sessions 검사는 accept된 순간부터 세션을 본다. 등록과
// start()는 세션의 샤드에서 이 순서로 실행된다. 그래서 바로 닫히는 세션도 맵에서 자신을 찾는다. post는
// 만든 순서대로 샤드에 닿으므로, 이 add() 뒤에 한 close_all()은 이 세션도 닫는다.
void session_manager::add(std::shared_ptr<session> s)
{
    live_.fetch_add(1, std::memory_order_relaxed);
    shard& home = s->home();
    asio::post(home.executor(),
               [&home, s = std::move(s)]
               {
                   home.add(s);
                   s->start();
               });
}

// Fan-out of one encoded packet: one post per shard, and every session gets the same shared_buffer
// (one copy of the bytes for all recipients). The tunnel check runs on the shard, because the tunnel
// table is session state.
//
// 인코딩된 패킷 하나의 팬아웃: 샤드마다 post 하나. 모든 세션이 같은 shared_buffer를 받는다 (모든
// 수신자에 바이트 복사본 하나). 터널 표는 세션 상태이므로 터널 확인은 샤드에서 한다.
void session_manager::broadcast(std::uint8_t tunnel_id, lpn::shared_buffer buf)
{
    for (auto& sh : shards_)
        asio::post(sh->executor(),
                   [&target = *sh, tunnel_id, buf]
                   {
                       target.broadcast_local(tunnel_id, buf);
                   });
}

// Server shutdown: each shard closes its own sessions. When the last one is gone and the server has
// released its work guards, every shard's io_context runs out of work.
//
// 서버 종료: 각 샤드가 자기 세션을 닫는다. 마지막 세션이 사라지고 서버가 work guard를 놓으면 모든
// 샤드의 io_context가 할 일이 없어진다.
void session_manager::close_all()
{
    for (auto& sh : shards_)
        asio::post(sh->executor(),
                   [&target = *sh]
                   {
                       target.close_all_local();
                   });
}
