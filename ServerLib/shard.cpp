#include "ServerLib/shard.h"

#include <utility>

#include "ServerLib/session.h"

shard::shard(std::atomic<std::size_t>& live)
    : live_(live)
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
    for (const auto id : removed_)
        sessions_.erase(id);
    removed_.clear();
}

// One post from the sending session's thread lands here; every recipient on this shard is then
// reached with plain calls. send() only queues and marks the session for the next flush, so frames
// from the broadcasts already waiting on this io_context go out together in one write per session.
// send() closes a session whose queue overflows, which is why remove() defers the erase.
//
// 보낸 세션의 스레드에서 온 post 하나가 여기에 닿는다. 그다음 이 샤드의 모든 수신자에게는 그냥
// 호출로 닿는다. send()는 큐에 넣고 세션에 다음 flush를 표시할 뿐이다. 그래서 이 io_context에 이미
// 기다리는 브로드캐스트들의 프레임이 세션마다 쓰기 한 번으로 함께 나간다. send()는 큐가 넘친 세션을
// 닫으므로 remove()가 지우기를 미룬다.
void shard::broadcast_local(std::uint8_t tunnel_id, const lpn::shared_buffer& buf)
{
    iterating_ = true;
    for (const auto& [id, s] : sessions_)
        if (s->tunnel_open(tunnel_id))
            s->send(buf);
    iterating_ = false;
    drop_removed();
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
