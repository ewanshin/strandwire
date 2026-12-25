#include "ServerLib/shard.h"

#include <algorithm>
#include <utility>

#include "ServerLib/session.h"

shard::shard(std::atomic<std::size_t>& live, std::size_t index)
    : live_(live),
      index_(index)
{}

void shard::add(std::shared_ptr<session> s)
{
    const auto id = s->id();
    sessions_.emplace(id, std::move(s));
}

// The session is gone from the count at once. Its map entry, the last strong reference, goes now
// or, inside a loop over the map, right after that loop.
//
// 세션은 즉시 수에서 빠진다. 마지막 강한 참조인 맵 항목은 지금, 또는 맵을 도는 루프 안이면 그 루프
// 직후에 빠진다.
void shard::remove(std::uint32_t id)
{
    live_.fetch_sub(1, std::memory_order_relaxed);
    if (iterating_)
        removed_.push_back(id);
    else
        sessions_.erase(id);
}

void shard::drop_removed()
{
    // members first: their pointers stay valid until the map entries below go
    // 멤버를 먼저 뺀다. 그 포인터는 아래의 맵 항목이 빠질 때까지 유효하다
    std::vector<std::pair<std::int32_t, session*>> members;
    members.swap(removed_members_);
    for (const auto& [room_id, s] : members)
        room_local_remove(room_id, s);
    for (const auto id : removed_)
        sessions_.erase(id);
    removed_.clear();
}

void shard::close_all_local()
{
    iterating_ = true;
    for (const auto& [id, s] : sessions_)
        s->close("server shutdown");
    iterating_ = false;
    drop_removed();
}

// Posting from the shard's own thread to its own io_context wakes no other thread. The post goes
// behind the handlers already queued, so the broadcasts that arrived together are flushed together.
//
// 샤드 자신의 스레드에서 자신의 io_context로 post하면 다른 스레드를 깨우지 않는다. post는 이미 쌓인
// 핸들러들 뒤에 들어가므로, 함께 도착한 브로드캐스트는 함께 flush된다.
void shard::want_flush(std::shared_ptr<session> s)
{
    dirty_.push_back(std::move(s));
    if (flush_posted_)
        return;
    flush_posted_ = true;
    asio::post(io_,
               [this]
               {
                   flush();
               });
}

// The list is swapped out first: a write that fails closes its session, and nothing here may
// assume dirty_ stays the same across a call into a session.
//
// 목록을 먼저 바꿔 꺼낸다. 실패한 쓰기는 세션을 닫으며, 세션을 호출하는 동안 dirty_가 그대로라고
// 가정하면 안 된다.
void shard::flush()
{
    flush_posted_ = false;
    std::vector<std::shared_ptr<session>> ready;
    ready.swap(dirty_);
    for (const auto& s : ready)
        s->flush();
    // keep the capacity for the next round
    // 다음 차례를 위해 용량을 남긴다
    ready.clear();
    if (dirty_.empty())
        dirty_.swap(ready);
}

// A rejected join leaves no empty room behind.
// 거절된 입장은 빈 방을 남기지 않는다.
std::size_t shard::room_join(std::int32_t room_id, std::uint32_t session_id, std::size_t from, std::size_t max_members,
                             std::size_t shard_count)
{
    const auto it = owned_rooms_.find(room_id);
    if (it != owned_rooms_.end())
    {
        owned_room& r = it->second;
        if (r.members.count(session_id) != 0)
            return r.members.size();
        if (r.members.size() >= max_members)
            return 0;
        r.members.emplace(session_id, from);
        ++r.per_shard[from];
        return r.members.size();
    }
    if (max_members == 0)
        return 0;
    owned_room& r = owned_rooms_[room_id];
    r.per_shard.assign(shard_count, 0);
    r.members.emplace(session_id, from);
    ++r.per_shard[from];
    return 1;
}

bool shard::room_leave(std::int32_t room_id, std::uint32_t session_id)
{
    const auto it = owned_rooms_.find(room_id);
    if (it == owned_rooms_.end())
        return false;
    owned_room& r = it->second;
    const auto m = r.members.find(session_id);
    if (m == r.members.end())
        return false;
    --r.per_shard[m->second];
    r.members.erase(m);
    if (r.members.empty())
        owned_rooms_.erase(it);
    return true;
}

const std::vector<std::uint32_t>* shard::room_shards(std::int32_t room_id) const
{
    const auto it = owned_rooms_.find(room_id);
    return it == owned_rooms_.end() ? nullptr : &it->second.per_shard;
}

bool shard::room_has(std::int32_t room_id, std::uint32_t session_id) const
{
    const auto it = owned_rooms_.find(room_id);
    return it != owned_rooms_.end() && it->second.members.count(session_id) != 0;
}

std::vector<shard::room_count> shard::room_counts() const
{
    std::vector<room_count> out;
    out.reserve(owned_rooms_.size());
    for (const auto& [room_id, r] : owned_rooms_)
        out.push_back({room_id, r.members.size()});
    return out;
}

// Kept in session id order, which is connection order. Over loopback that writes the sockets of one
// client process back to back, so the writes wake fewer client processes. In join order (random) the
// server spent 82% instead of 71% of a core in the kernel at 1000 sessions, 1M msg/s, 1 thread.
//
// 세션 id 순서, 즉 연결 순서로 둔다. 루프백에서는 클라이언트 프로세스 하나의 소켓들을 연달아 쓰게 되어
// 쓰기가 깨우는 클라이언트 프로세스가 적다. 입장 순서(무작위)로 두면 세션 1000개, 1M msg/s, 1스레드에서
// 서버가 코어 하나의 71%가 아니라 82%를 커널에서 썼다.
void shard::room_local_add(std::int32_t room_id, session* s)
{
    auto& list = local_rooms_[room_id];
    const auto pos = std::lower_bound(list.begin(), list.end(), s->id(),
                                      [](const session* a, std::uint32_t id)
                                      {
                                          return a->id() < id;
                                      });
    list.insert(pos, s);
}

void shard::room_local_remove(std::int32_t room_id, session* s)
{
    if (iterating_)
    {
        removed_members_.emplace_back(room_id, s);
        return;
    }
    const auto it = local_rooms_.find(room_id);
    if (it == local_rooms_.end())
        return;
    auto& list = it->second;
    const auto pos = std::find(list.begin(), list.end(), s);
    if (pos != list.end())
        list.erase(pos);
    if (list.empty())
        local_rooms_.erase(it);
}

// One post from the room's owner lands here (or a plain call on the owner itself); every member on
// this shard is then reached with plain calls. send() only queues and marks the session for the next
// flush, so frames from the room packets already waiting on this io_context go out together in one
// write per session. send() closes a session whose queue overflows, which is why both its removal from
// the member list and its map entry wait until the loop ends.
//
// 방을 맡은 샤드에서 온 post 하나가 여기에 닿는다(맡은 샤드 자신이면 그냥 호출). 그다음 이 샤드의 모든
// 멤버에게는 그냥 호출로 닿는다. send()는 큐에 넣고 세션에 다음 flush를 표시할 뿐이다. 그래서 이
// io_context에 이미 기다리는 방 패킷들의 프레임이 세션마다 쓰기 한 번으로 함께 나간다. send()는 큐가
// 넘친 세션을 닫으므로, 멤버 목록에서 빼는 것과 맵 항목을 지우는 것 모두 루프가 끝날 때까지 미룬다.
void shard::room_broadcast_local(std::int32_t room_id, std::uint8_t tunnel_id, const lpn::shared_buffer& buf,
                                 std::uint32_t except)
{
    const auto it = local_rooms_.find(room_id);
    if (it == local_rooms_.end())
        return;
    iterating_ = true;
    for (session* s : it->second)
        if (s->id() != except && s->tunnel_open(tunnel_id))
            s->send(buf);
    iterating_ = false;
    drop_removed();
}
