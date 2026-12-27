#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "ServerLib/shard.h"
#include "common/lpn/frame_io.h"

class session;

// The shards and the counters every session shares. Holds no lock: each shard's sessions are
// touched only on that shard's thread, and everything that crosses threads is a post or an atomic.
//
// 샤드들과 모든 세션이 공유하는 카운터. 락이 없다: 각 샤드의 세션은 그 샤드의 스레드에서만 만지고,
// 스레드를 건너는 것은 모두 post이거나 atomic이다.
class session_manager
{
public:
    // shard_count is clamped to at least 1
    // shard_count는 최소 1로 보정한다
    explicit session_manager(unsigned shard_count);

    session_manager(const session_manager&) = delete;
    session_manager& operator=(const session_manager&) = delete;

    std::size_t shard_count() const noexcept
    {
        return shards_.size();
    }
    shard& shard_at(std::size_t i) noexcept
    {
        return *shards_[i];
    }

    // Any thread. Counts s at once, then registers and starts it on its own shard.
    // 어느 스레드에서든. s를 바로 세고, 자기 샤드에서 등록하고 시작한다.
    void add(std::shared_ptr<session> s);
    // Any thread. Sessions counted by add() and not yet closed.
    // 어느 스레드에서든. add()가 세고 아직 닫히지 않은 세션 수.
    std::size_t count() const noexcept
    {
        return live_.load(std::memory_order_relaxed);
    }

    // Any thread. Closes every live session on its own shard.
    // 어느 스레드에서든. 살아 있는 모든 세션을 각자의 샤드에서 닫는다.
    void close_all();

    // Chat rooms. Each room is owned by one shard, which alone keeps its member list; joins, leaves and the
    // room's packets pass through it in one order. Delivery is one post per shard that has members, then
    // the shard's local member list. Every call below runs on the shard of the session it names.
    //
    // 채팅방. 방마다 샤드 하나가 맡고, 그 샤드만 멤버 목록을 가진다. 입장, 퇴장, 방의 패킷이 한 순서로
    // 그 샤드를 거친다. 전달은 멤버가 있는 샤드마다 post 하나, 그다음 그 샤드의 멤버 목록이다. 아래 호출은
    // 모두 그것이 가리키는 세션의 샤드에서 실행한다.
    shard& room_owner(std::int32_t room_id) noexcept
    {
        return *shards_[static_cast<std::uint32_t>(room_id) % shards_.size()];
    }
    // Called with the member count after the join, or 0 when the room was full. Runs on s's shard, only if s did
    // not abandon the join meanwhile (leave_room()).
    //
    // 입장 뒤 인원, 방이 가득 찼으면 0과 함께 불린다. s의 샤드에서, 그 사이에 s가 입장을 버리지 않았을 때만
    // 실행된다(leave_room()).
    using room_join_done = void (*)(session& s, std::int32_t room_id, std::size_t member_count);
    // s must be in no room. joined_noti goes to the other members on success; left_noti is kept for leave_room().
    //
    // s는 어느 방에도 없어야 한다. 성공하면 joined_noti가 다른 멤버들에게 간다. left_noti는 leave_room()을 위해
    // 보관한다.
    void join_room(const std::shared_ptr<session>& s, std::int32_t room_id, lpn::shared_buffer joined_noti,
                   lpn::shared_buffer left_noti, room_join_done done);
    // s leaves its room now, a join in flight included: no later room packet reaches it. The owner then drops it
    // and sends the left_noti given to join_room to the others. Also called by session::close().
    //
    // s는 지금 방에서 나간다. 진행 중인 입장도 버린다. 이후 방 패킷은 s에 닿지 않는다. 그다음 맡은 샤드가 s를
    // 빼고 join_room에 준 left_noti를 다른 멤버들에게 보낸다. session::close()도 부른다.
    void leave_room(session& s);
    // buf to every member of s's room, s included; dropped if the owner does not count s as a member.
    // s의 방의 모든 멤버에게(s 포함) buf를 보낸다. 맡은 샤드가 s를 멤버로 세지 않으면 버린다.
    void room_send(session& s, lpn::shared_buffer buf);
    // Called with every room in room_id order. Runs on s's shard, only if s did not close and its LOBBY tunnel was
    // not disconnected meanwhile.
    //
    // 모든 방과 함께 room_id 순서로 불린다. s의 샤드에서, 그 사이에 s가 닫히지 않았고 LOBBY 터널이 DISCONNECT되지
    // 않았을 때만 실행된다.
    using room_list_done = void (*)(session& s, const std::vector<shard::room_count>& rooms);
    // Asks every shard for the rooms it owns and gathers the answers on s's shard.
    // 모든 샤드에 맡은 방을 묻고, 답을 s의 샤드에서 모은다.
    void list_rooms(const std::shared_ptr<session>& s, room_list_done done);

    // Id counters. Session ids number every connection; player ids are issued at login only.
    // Atomics because sessions call these from their shards, i.e. from any worker thread.
    //
    // id 카운터. 세션 id는 모든 연결에 번호를 매기고, 플레이어 id는 로그인 때만 발급한다.
    // 세션이 자기 샤드에서, 즉 어느 워커 스레드에서든 호출하므로 atomic이다.
    std::uint32_t next_session_id()
    {
        return next_session_id_++;
    }
    std::int32_t next_player_id()
    {
        return next_player_id_++;
    }

private:
    // On the owner's thread: buf to the room's members on every shard, except session `except` (0 = none).
    // 맡은 샤드의 스레드에서: 모든 샤드의 방 멤버에게 buf를 보낸다. 세션 `except`는 뺀다 (0 = 없음).
    void room_fan_out(shard& owner, std::int32_t room_id, const lpn::shared_buffer& buf, std::uint32_t except);

    // declared before shards_, which keep a reference to it
    // shards_가 참조를 쥐므로 그보다 먼저 선언한다
    std::atomic<std::size_t> live_{0};
    std::vector<std::unique_ptr<shard>> shards_;
    std::atomic<std::uint32_t> next_session_id_{1};
    std::atomic<std::int32_t> next_player_id_{1};
};
