#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include "wirecore/backend/backend_sessions.h"
#include "wirecore/backend/backend_shard.h"

// The rooms as one shard sees them. Shard thread only, so nothing here needs a lock.
// - Owned rooms (this shard is the room's owner): every member as its session key and shard, and how many members
//   live on each shard. Joins, leaves and the room's lines are ordered here.
// - Local members: the members that live on this shard, whoever owns the room, as room -> gateway -> ctxs ascending,
//   which is the shape of one MULTICAST record.
//
// 샤드 하나가 보는 방. 샤드 스레드 전용이므로 여기의 어느 것도 락이 필요 없다.
// - 맡은 방(이 샤드가 방의 맡은 샤드다): 모든 멤버를 세션 키와 샤드로, 그리고 샤드마다 사는 멤버 수.
//   입장, 퇴장, 방의 메시지가 여기서 순서가 정해진다.
// - 로컬 멤버: 방을 누가 맡든 이 샤드에 사는 멤버. 방 -> gateway -> 오름차순 ctx로 둔다. MULTICAST 레코드 하나의
//   모양이다.
class chat_rooms
{
public:
    // ---- owned rooms ----

    struct join_result
    {
        std::size_t members = 0; // after the join; 0 = the room is full / 입장 뒤 인원. 0 = 방이 가득 찼다
        bool added = false; // a new member, so the others get a notice / 새 멤버다. 그래서 다른 멤버가 알림을 받는다
    };
    // Adds k (living on shard `from`) under `ticket`, creating the room. A key that is already a member stays as it is
    // (added false); chat_service never joins a key twice without a leave between.
    //
    // k(샤드 `from`에 산다)를 `ticket`으로 넣고, 방이 없으면 만든다. 이미 멤버인 키는 그대로 둔다(added는 false).
    // chat_service는 한 키를 사이에 퇴장 없이 두 번 넣지 않는다.
    join_result join(std::int32_t room_id, const wirecore::session_key& k, std::uint64_t ticket, std::size_t from,
                     std::size_t max_members, std::size_t shard_count);
    // Removes k if it is a member under `ticket`, so a late leave cannot remove a later join; the room goes with its
    // last member.
    //
    // k가 `ticket`으로 멤버이면 뺀다. 그래서 늦게 온 퇴장이 나중의 입장을 빼지 못한다. 마지막 멤버가 나가면 방도
    // 없어진다.
    bool leave(std::int32_t room_id, const wirecore::session_key& k, std::uint64_t ticket);
    bool has(std::int32_t room_id, const wirecore::session_key& k) const;
    // Members per shard index, or nullptr when the room does not exist.
    // 샤드 번호별 멤버 수. 방이 없으면 nullptr.
    const std::vector<std::uint32_t>* shards_of(std::int32_t room_id) const;
    struct room_count
    {
        std::int32_t room_id;
        std::size_t members;
    };
    // Every owned room, in no order.
    // 맡은 모든 방. 순서는 없다.
    std::vector<room_count> counts() const;

    // ---- local members ----

    void local_add(std::int32_t room_id, const wirecore::session_key& k);
    void local_remove(std::int32_t room_id, const wirecore::session_key& k);
    // One send_multicast per gateway with local members of room_id, except `except` (nullptr = none). send_multicast
    // calls no service callback, so the lists stay as they are while this walks them.
    //
    // room_id의 로컬 멤버가 있는 gateway마다 send_multicast 하나. `except`는 뺀다(nullptr = 없음). send_multicast는
    // 서비스 콜백을 부르지 않으므로 여기서 도는 동안 목록은 그대로다.
    void multicast(wirecore::backend_shard& shard, std::int32_t room_id, std::span<const char> payload,
                   const wirecore::session_key* except);

private:
    struct member
    {
        std::size_t shard;
        std::uint64_t ticket;
    };
    struct owned_room
    {
        std::unordered_map<wirecore::session_key, member, wirecore::session_key_hash> members;
        std::vector<std::uint32_t> per_shard;
    };
    // Every session of the service is on the LOBBY tunnel (the gateway routes by tunnel id = server type), so a
    // gateway and a ctx name a member here.
    //
    // 서비스의 모든 세션은 LOBBY 터널에 있다(gateway는 터널 id = 서버 type으로 라우팅한다). 그래서 여기서는 gateway와
    // ctx가 멤버를 가리킨다.
    struct gateway_members
    {
        std::uint64_t gateway;
        std::vector<std::uint32_t> ctxs; // ascending / 오름차순
    };

    std::unordered_map<std::int32_t, owned_room> owned_;
    std::unordered_map<std::int32_t, std::vector<gateway_members>> local_;
    // ctxs of a record with one member left out, kept for their capacity
    // 멤버 하나를 뺀 레코드의 ctx. 용량을 다시 쓰려고 보관한다
    std::vector<std::uint32_t> scratch_;
};
