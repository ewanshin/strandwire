#include "ServerLib/session_manager.h"

#include <algorithm>

#include "ServerLib/session.h"
#include "common/lpn/wire.h"

session_manager::session_manager(unsigned shard_count)
{
    shard_count = std::max(1u, shard_count);
    shards_.reserve(shard_count);
    for (unsigned i = 0; i < shard_count; ++i)
        shards_.push_back(std::make_unique<shard>(live_, i));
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

// The answer is posted back to s's shard after the owner has added s, so it reaches s's shard before
// any room packet the owner sends later. Posts between two io_contexts keep their order.
//
// 답은 맡은 샤드가 s를 넣은 뒤 s의 샤드로 post된다. 그래서 맡은 샤드가 나중에 보내는 어떤 방 패킷보다
// 먼저 s의 샤드에 닿는다. 두 io_context 사이의 post는 순서를 지킨다.
void session_manager::join_room(const std::shared_ptr<session>& s, std::int32_t room_id, lpn::shared_buffer joined_noti,
                                lpn::shared_buffer left_noti, room_join_done done)
{
    s->set_room(session::room_status::joining, room_id, left_noti);
    shard& owner = room_owner(room_id);
    const std::uint32_t id = s->id();
    const std::size_t from = s->home().index();
    const std::size_t max_members = s->context().max_room_members;
    asio::post(owner.executor(),
               [this, &owner, s, room_id, id, from, max_members, joined_noti = std::move(joined_noti),
                left_noti = std::move(left_noti), done]
               {
                   const std::size_t count = owner.room_join(room_id, id, from, max_members, shards_.size());
                   if (count != 0)
                       room_fan_out(owner, room_id, joined_noti, id);
                   asio::post(s->home().executor(),
                              [this, &owner, s, room_id, id, count, left_noti, done]
                              {
                                  constexpr auto LOBBY = static_cast<std::uint8_t>(lpn::tunnel::lobby);
                                  if (!s->is_open() || !s->tunnel_open(LOBBY))
                                  {
                                      // Closed, or its LOBBY tunnel closed, while joining. Neither saw a
                                      // room to leave, so leave here.
                                      //
                                      // 입장 중에 닫혔거나 LOBBY 터널이 닫혔다. 어느 쪽도 나갈 방을 보지
                                      // 못했으므로 여기서 나간다.
                                      if (s->is_open())
                                          s->set_room(session::room_status::none, 0, {});
                                      if (count != 0)
                                          asio::post(owner.executor(),
                                                     [this, &owner, room_id, id, left_noti]
                                                     {
                                                         if (owner.room_leave(room_id, id))
                                                             room_fan_out(owner, room_id, left_noti, 0);
                                                     });
                                      return;
                                  }
                                  if (count == 0)
                                  {
                                      s->set_room(session::room_status::none, 0, {});
                                  }
                                  else
                                  {
                                      s->set_room(session::room_status::joined, room_id, left_noti);
                                      s->home().room_local_add(room_id, s.get());
                                  }
                                  done(*s, room_id, count);
                              });
               });
}

void session_manager::leave_room(session& s)
{
    if (s.room() != session::room_status::joined)
        return;
    const std::int32_t room_id = s.room_id();
    const std::uint32_t id = s.id();
    lpn::shared_buffer left_noti = s.room_left_noti();
    s.home().room_local_remove(room_id, &s);
    s.set_room(session::room_status::none, 0, {});
    shard& owner = room_owner(room_id);
    asio::post(owner.executor(),
               [this, &owner, room_id, id, left_noti = std::move(left_noti)]
               {
                   if (owner.room_leave(room_id, id))
                       room_fan_out(owner, room_id, left_noti, 0);
               });
}

void session_manager::room_send(session& s, lpn::shared_buffer buf)
{
    if (s.room() != session::room_status::joined)
        return;
    const std::int32_t room_id = s.room_id();
    const std::uint32_t id = s.id();
    shard& owner = room_owner(room_id);
    asio::post(owner.executor(),
               [this, &owner, room_id, id, buf = std::move(buf)]
               {
                   if (owner.room_has(room_id, id))
                       room_fan_out(owner, room_id, buf, 0);
               });
}

// Each shard answers with a post back to s's shard. The gather state is touched only there, so it needs
// no lock and no atomic counter.
//
// 각 샤드는 s의 샤드로 post해서 답한다. 모으는 상태는 그 샤드에서만 만지므로 락도 atomic 카운터도
// 필요 없다.
void session_manager::list_rooms(const std::shared_ptr<session>& s, room_list_done done)
{
    struct gather
    {
        std::vector<shard::room_count> rooms;
        std::size_t pending = 0;
    };
    auto g = std::make_shared<gather>();
    g->pending = shards_.size();
    for (auto& sh : shards_)
        asio::post(sh->executor(),
                   [&source = *sh, s, g, done]
                   {
                       asio::post(s->home().executor(),
                                  [s, g, done, part = source.room_counts()]
                                  {
                                      g->rooms.insert(g->rooms.end(), part.begin(), part.end());
                                      if (--g->pending != 0)
                                          return;
                                      constexpr auto LOBBY = static_cast<std::uint8_t>(lpn::tunnel::lobby);
                                      if (!s->is_open() || !s->tunnel_open(LOBBY))
                                          return;
                                      std::sort(g->rooms.begin(), g->rooms.end(),
                                                [](const shard::room_count& a, const shard::room_count& b)
                                                {
                                                    return a.room_id < b.room_id;
                                                });
                                      done(*s, g->rooms);
                                  });
                   });
}

// Fan-out of one encoded packet: every recipient gets the same shared_buffer (one copy of the bytes).
// The owner's own members get it with a plain call, the other shards with one post each, not one per
// session. Each shard therefore sees the room's packets in the owner's order. The tunnel check runs
// on the members' shard, because the tunnel table is session state.
//
// 인코딩된 패킷 하나의 팬아웃: 모든 수신자가 같은 shared_buffer(바이트 복사본 하나)를 받는다. 맡은
// 샤드 자신의 멤버에게는 그냥 호출로, 다른 샤드에는 세션마다가 아니라 샤드마다 post 하나로 보낸다.
// 그래서 각 샤드는 방의 패킷을 맡은 샤드의 순서대로 본다. 터널 표는 세션 상태이므로 터널 확인은
// 멤버의 샤드에서 한다.
void session_manager::room_fan_out(shard& owner, std::int32_t room_id, const lpn::shared_buffer& buf,
                                   std::uint32_t except)
{
    const std::vector<std::uint32_t>* per_shard = owner.room_shards(room_id);
    if (per_shard == nullptr)
        return;
    constexpr auto LOBBY = static_cast<std::uint8_t>(lpn::tunnel::lobby);
    for (std::size_t i = 0; i < shards_.size(); ++i)
    {
        if ((*per_shard)[i] == 0)
            continue;
        shard& target = *shards_[i];
        if (&target == &owner)
            target.room_broadcast_local(room_id, LOBBY, buf, except);
        else
            asio::post(target.executor(),
                       [&target, room_id, buf, except]
                       {
                           target.room_broadcast_local(room_id, LOBBY, buf, except);
                       });
    }
}
