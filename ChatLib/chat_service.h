#pragma once

// The LOBBY service of ChatServer: the handlers and rooms of docs/protocol.md section 8 on wirecore's backend. One
// chat_service per shard; each runs only on its shard's thread. A session is one LOBBY tunnel (gateway, tunnel, ctx).
// Rooms are owned by shard room_id % shards, as in the single server, and every record to a session is sent by that
// session's shard, which gives the ordering rules of the protocol.
//
// ChatServer의 LOBBY 서비스: docs/protocol.md 8절의 핸들러와 방을 wirecore 뒷단 위에 둔다. 샤드마다 chat_service
// 하나이고, 각각 자기 샤드 스레드에서만 돈다. 세션은 LOBBY 터널 하나다(gateway, 터널, ctx). 방은 단일 서버처럼
// room_id % 샤드 수의 샤드가 맡는다. 세션으로 가는 모든 레코드는 그 세션의 샤드가 보낸다. 그것이 프로토콜의 순서
// 규칙을 준다.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

#include "ChatLib/chat_rooms.h"
#include "ChatLib/chat_shared.h"
#include "wirecore/backend/backend_sessions.h"
#include "wirecore/backend/shard_service.h"
#include "wirecore/lpn/dispatcher.h"

class chat_service final : public wirecore::shard_service
{
public:
    // `shared` must outlive the service; chat_shared::attach() must run before the shards start.
    // `shared`는 서비스보다 오래 살아야 한다. chat_shared::attach()는 샤드가 시작하기 전에 돌아야 한다.
    chat_service(chat_shared& shared, std::size_t shard_index);
    ~chat_service() override;

    std::unique_ptr<wirecore::service_session> on_open(wirecore::backend_shard& shard,
                                                       const wirecore::session_key& k) override;
    void on_data(wirecore::backend_shard& shard, const wirecore::session_key& k, wirecore::service_session* s,
                 std::span<const char> payload) override;
    // Leaves the room as leave_room_req would, without a reply; the login stays. on_reattach is the default and does
    // nothing: the session comes back logged in and in no room.
    //
    // leave_room_req처럼 방에서 나가되 답은 없다. 로그인은 남는다. on_reattach는 기본 구현이고 아무것도 하지 않는다.
    // 세션은 로그인한 채 어느 방에도 없이 돌아온다.
    void on_detach(wirecore::backend_shard& shard, const wirecore::session_key& k,
                   wirecore::service_session* s) override;
    void on_close(wirecore::backend_shard& shard, const wirecore::session_key& k, wirecore::service_session* s,
                  wirecore::close_reason why) override;

private:
    struct player;
    // what a handler gets: the service, the session's key and its player
    // 핸들러가 받는 것: 서비스, 세션의 키, 그 플레이어
    struct call;
    // an encoded LOBBY message (msgid + protobuf) shared by every shard it is posted to
    // 인코딩된 LOBBY 메시지(msgid + protobuf). post하는 모든 샤드가 함께 쓴다
    using payload_ptr = std::shared_ptr<const std::vector<char>>;
    struct room_gather;

    wirecore::backend_shard& home();
    // Leaves the room, or abandons the join in flight: from now on nothing of the room reaches k.
    // 방에서 나가거나 진행 중인 입장을 버린다. 이제부터 방의 어떤 것도 k에 닿지 않는다.
    void leave_room(const wirecore::session_key& k, player& p);
    // leave_room if in a room or joining one.
    // 방에 있거나 입장 중이면 leave_room.
    void drop_room(const wirecore::session_key& k, player& p);

    // Posted to the owner of the room.
    // 방을 맡은 샤드로 post한다.
    void owner_join(std::int32_t room_id, wirecore::session_key k, std::uint64_t ticket, std::size_t from,
                    payload_ptr joined_noti);
    void owner_leave(std::int32_t room_id, wirecore::session_key k, std::uint64_t ticket, payload_ptr left_noti);
    void owner_line(std::int32_t room_id, wirecore::session_key k, payload_ptr line);
    void fan_out(std::int32_t room_id, const payload_ptr& msg, const wirecore::session_key* except);
    // Posted to a shard with members, by the owner.
    // 맡은 샤드가 멤버가 있는 샤드로 post한다.
    void local_fan_out(std::int32_t room_id, const payload_ptr& msg, const wirecore::session_key* except);
    // Posted back to the joiner's shard by the owner.
    // 맡은 샤드가 입장하는 세션의 샤드로 되돌려 post한다.
    void join_done(wirecore::session_key k, std::uint64_t ticket, std::int32_t room_id, std::size_t members);
    // Posted to every shard, then the answers back to the asker's shard.
    // 모든 샤드로 post하고, 답을 묻는 세션의 샤드로 되돌려 post한다.
    void list_rooms(const wirecore::session_key& k, player& p);
    void list_part(const std::shared_ptr<room_gather>& g, std::vector<chat_rooms::room_count> part);

    chat_shared& shared_;
    std::size_t index_;
    wirecore::lpn::message_dispatcher<call> lobby_;
    chat_rooms rooms_;
    // every session of this shard, attached or detached, from on_open to on_close
    // 이 샤드의 모든 세션. 붙어 있든 detach됐든 on_open부터 on_close까지
    std::unordered_map<wirecore::session_key, player*, wirecore::session_key_hash> players_;
    // Names one join (player::ticket, kept by the owner with the member) or one attachment (player::epoch) of a session
    // on this shard. Never reused, so a late answer cannot reach a later join or a later session with the same key.
    //
    // 이 샤드에서 세션의 입장 하나(player::ticket. 맡은 샤드가 멤버와 함께 보관한다)나 붙음 하나(player::epoch)를
    // 가리킨다. 다시 쓰지 않는다. 그래서 늦은 답이 나중의 입장이나 같은 키의 나중 세션에 닿지 않는다.
    std::uint64_t next_serial_ = 0;
};
