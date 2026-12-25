#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <asio.hpp>

#include "common/lpn/frame_io.h"

class session;

// One worker thread's share of the server: an io_context run by exactly that thread, and the
// sessions that live on it. Everything below except executor() and io() is called only on the
// shard's own thread, so none of it needs a lock and a session needs no strand.
//
// 서버에서 워커 스레드 하나의 몫: 그 스레드 하나만 돌리는 io_context와 그 위에 사는 세션들.
// executor()와 io()를 뺀 아래의 모든 것은 샤드 자신의 스레드에서만 부른다. 그래서 락이 필요 없고
// 세션에 strand가 필요 없다.
class shard
{
public:
    using executor_type = asio::io_context::executor_type;

    // live counts every session on every shard; add() raises it in session_manager, remove() lowers it.
    // index is this shard's position in session_manager.
    //
    // live는 모든 샤드의 세션을 센다. session_manager의 add()가 올리고 remove()가 내린다.
    // index는 session_manager 안에서 이 샤드의 자리다.
    shard(std::atomic<std::size_t>& live, std::size_t index);

    shard(const shard&) = delete;
    shard& operator=(const shard&) = delete;

    asio::io_context& io() noexcept
    {
        return io_;
    }
    executor_type executor() noexcept
    {
        return io_.get_executor();
    }
    std::size_t index() const noexcept
    {
        return index_;
    }

    // Shard thread only. The map holds the one strong reference that keeps a live session alive.
    // 샤드 스레드 전용. 맵이 살아 있는 세션을 살려 두는 강한 참조 하나를 쥔다.
    void add(std::shared_ptr<session> s);
    // Shard thread only. Called by session::close(); safe in the middle of a loop over the sessions.
    // 샤드 스레드 전용. session::close()가 부른다. 세션을 도는 루프 도중에도 안전하다.
    void remove(std::uint32_t id);

    // Shard thread only. Closes every session here.
    // 샤드 스레드 전용. 여기 있는 모든 세션을 닫는다.
    void close_all_local();

    // Shard thread only. s has frames queued and no write in flight: it is written at the next
    // flush, which runs after the handlers already queued on this io_context.
    //
    // 샤드 스레드 전용. s에 큐에 쌓인 프레임이 있고 진행 중인 쓰기가 없다. 다음 flush에서 쓴다.
    // flush는 이 io_context에 이미 쌓인 핸들러들 뒤에 실행된다.
    void want_flush(std::shared_ptr<session> s);

    // Rooms this shard owns (session_manager::room_owner). The owner alone keeps a room's member list, so joins,
    // leaves and the room's lines are ordered here. Shard thread only.
    //
    // 이 샤드가 맡은 방(session_manager::room_owner). 방의 멤버 목록은 맡은 샤드만 가지므로 입장, 퇴장,
    // 방의 메시지가 여기서 순서가 정해진다. 샤드 스레드 전용.
    //
    // Adds session_id (living on shard `from`) to the room, creating it. Returns the member count after the join,
    // or 0 when the room already has max_members.
    //
    // session_id(샤드 `from`에 산다)를 방에 넣고, 없으면 방을 만든다. 입장 뒤 인원을 돌려주고, 방이 이미
    // max_members명이면 0을 돌려준다.
    std::size_t room_join(std::int32_t room_id, std::uint32_t session_id, std::size_t from, std::size_t max_members,
                          std::size_t shard_count);
    // Removes session_id; the room goes with its last member. False if it was not a member.
    // session_id를 뺀다. 마지막 멤버가 나가면 방도 없어진다. 멤버가 아니었으면 false.
    bool room_leave(std::int32_t room_id, std::uint32_t session_id);
    // Members per shard index, or nullptr when the room does not exist.
    // 샤드 번호별 멤버 수. 방이 없으면 nullptr.
    const std::vector<std::uint32_t>* room_shards(std::int32_t room_id) const;
    bool room_has(std::int32_t room_id, std::uint32_t session_id) const;
    struct room_count
    {
        std::int32_t room_id;
        std::size_t members;
    };
    // Every room this shard owns, in no order.
    // 이 샤드가 맡은 모든 방. 순서는 없다.
    std::vector<room_count> room_counts() const;

    // Room members that live on this shard, whoever owns the room. Shard thread only.
    // 이 샤드에 사는 방 멤버. 방을 누가 맡든 상관없다. 샤드 스레드 전용.
    void room_local_add(std::int32_t room_id, session* s);
    // safe in the middle of a loop over the sessions, like remove()
    // remove()처럼 세션을 도는 루프 도중에도 안전하다
    void room_local_remove(std::int32_t room_id, session* s);
    // Queues buf on the local members of room_id that have tunnel_id open, except session `except` (0 = none).
    // room_id의 이 샤드 멤버 중 tunnel_id가 열린 세션의 큐에 buf를 넣는다. 세션 `except`는 뺀다 (0 = 없음).
    void room_broadcast_local(std::int32_t room_id, std::uint8_t tunnel_id, const lpn::shared_buffer& buf,
                              std::uint32_t except);

private:
    void flush();
    void drop_removed();

    // a room this shard owns: who is in it, and how many of them live on each shard
    // 이 샤드가 맡은 방: 누가 있는지, 그리고 그중 각 샤드에 몇 명이 사는지
    struct owned_room
    {
        std::unordered_map<std::uint32_t, std::size_t> members; // session id -> its shard / 세션 id -> 그 샤드
        std::vector<std::uint32_t> per_shard;
    };

    // concurrency hint 1: only one thread runs it
    // 동시성 힌트 1: 스레드 하나만 돌린다
    asio::io_context io_{1};
    std::atomic<std::size_t>& live_;
    std::unordered_map<std::uint32_t, std::shared_ptr<session>> sessions_;
    // set while a loop walks sessions_; remove() then defers the erase to removed_
    // 루프가 sessions_를 도는 동안 켜진다. 그때 remove()는 지우기를 removed_로 미룬다
    bool iterating_ = false;
    std::vector<std::uint32_t> removed_;
    std::size_t index_;
    std::unordered_map<std::int32_t, owned_room> owned_rooms_;
    // room id -> members living here; a session is in at most one list
    // 방 id -> 여기 사는 멤버. 세션은 많아야 한 목록에 있다
    std::unordered_map<std::int32_t, std::vector<session*>> local_rooms_;
    // room_local_remove() calls made during a loop, applied by drop_removed()
    // 루프 도중의 room_local_remove() 호출. drop_removed()가 적용한다
    std::vector<std::pair<std::int32_t, session*>> removed_members_;
    // sessions waiting for the next flush, and whether that flush is already posted
    // 다음 flush를 기다리는 세션들, 그리고 그 flush가 이미 post됐는지
    std::vector<std::shared_ptr<session>> dirty_;
    bool flush_posted_ = false;
};
