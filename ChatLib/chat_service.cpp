#include "ChatLib/chat_service.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include <asio.hpp>

#include "chat.pb.h"
#include "error_code.pb.h"
#include "wirecore/common/utf8.h"
#include "wirecore/logging/server_log.h"
#include "wirecore/lpn/msgid.h"

namespace
{

constexpr std::size_t MAX_NAME_BYTES = 64;

std::string key_text(const wirecore::session_key& k)
{
    return std::to_string(k.gateway) + "/" + std::to_string(k.ctx);
}

const char* reason_text(wirecore::close_reason why)
{
    switch (why)
    {
    case wirecore::close_reason::disconnect:
        return "disconnected";
    case wirecore::close_reason::timeout:
        return "timeout";
    case wirecore::close_reason::gateway_down:
        return "gateway down or server stopping";
    case wirecore::close_reason::closed_by_service:
        return "closed by the server";
    case wirecore::close_reason::replaced:
        return "replaced";
    case wirecore::close_reason::linger_ended:
        return "not back in time";
    }
    return "unknown";
}

} // namespace

// The login and room state of one session.
// 세션 하나의 로그인과 방 상태.
struct chat_service::player : wirecore::service_session
{
    enum class room_state
    {
        none,
        joining, // join_room_req posted to the owner, no answer yet / 맡은 샤드에 입장을 post했고 아직 답이 없다
        joined,
    };

    bool logged_in() const noexcept
    {
        return id != 0;
    }

    std::int32_t id = 0; // 0 until login_req succeeds; ids start at 1 / login_req가 성공할 때까지 0. id는 1부터
    std::string name;
    room_state room = room_state::none;
    std::int32_t room_id = 0;
    // the last join's ticket; join_done answers only that one
    // 마지막 입장의 ticket. join_done은 그것에만 답한다
    std::uint64_t ticket = 0;
    // what the other members get when this session leaves
    // 이 세션이 나갈 때 다른 멤버들이 받는 것
    payload_ptr left_noti;
    // names this attachment of the session: new in on_open and on_detach, so a room list asked before a detach, or by
    // a session that was replaced, is not answered to what came after
    //
    // 세션의 이번 붙음을 가리킨다. on_open과 on_detach에서 새로 받는다. 그래서 detach 전에 물었거나 교체된 세션이 물은
    // 방 목록은 그 뒤의 것에 답하지 않는다
    std::uint64_t epoch = 0;
};

// Handlers run on the session's shard. Each request gets exactly one reply, success or not; the reply to
// join_room_req and room_list_req comes later, from join_done and list_part.
//
// 핸들러는 세션의 샤드에서 돈다. 모든 요청은 성공이든 아니든 정확히 하나의 답을 받는다. join_room_req와
// room_list_req의 답은 나중에 join_done과 list_part에서 온다.
struct chat_service::call
{
    chat_service& svc;
    const wirecore::session_key& k;
    player& p;

    void reply(const google::protobuf::Message& m)
    {
        svc.home().send_data(k, wirecore::lpn::encode_message(m));
    }

    payload_ptr member_noti(bool joined) const
    {
        chat::room_member_noti noti;
        noti.set_player_id(p.id);
        noti.set_name(p.name);
        noti.set_joined(joined);
        return std::make_shared<const std::vector<char>>(wirecore::lpn::encode_message(noti));
    }

    // protobuf lets non-UTF-8 strings through in proto2, so the name is checked here.
    // proto2에서 protobuf는 UTF-8이 아닌 문자열을 통과시키므로 이름을 여기서 검사한다.
    void on_login_req(const chat::login_req& req)
    {
        chat::login_res res;
        if (p.logged_in())
        {
            res.set_error_code_(nserror::ALREADY_LOGGED_IN);
        }
        else if (req.name().empty() || req.name().size() > MAX_NAME_BYTES || !wirecore::utf8::is_valid(req.name()))
        {
            res.set_error_code_(nserror::INVALID_NAME);
        }
        else
        {
            p.id = svc.shared_.next_player_id();
            p.name = req.name();
            res.set_error_code_(nserror::SUCCESS);
            res.set_player_id(p.id);
            server_log.info("[chat ", key_text(k), "] login ok: id=", p.id, " name=", p.name);
        }
        reply(res);
    }

    // chat_res first, then the line goes through the owner, which sends it to every member, the sender included.
    // The name comes from the session, so it cannot be forged.
    //
    // 먼저 chat_res, 그다음 줄은 맡은 샤드를 거쳐 보낸 쪽을 포함한 모든 멤버에게 간다. 이름은 세션에서 오므로
    // 위조할 수 없다.
    void on_chat_req(const chat::chat_req& req)
    {
        chat::chat_res res;
        if (!p.logged_in())
        {
            res.set_error_code_(nserror::NOT_LOGGED_IN);
        }
        else if (p.room != player::room_state::joined)
        {
            res.set_error_code_(nserror::NOT_IN_ROOM);
        }
        else if (!wirecore::utf8::is_valid(req.text()))
        {
            res.set_error_code_(nserror::INVALID_TEXT);
        }
        else
        {
            res.set_error_code_(nserror::SUCCESS);
            reply(res);
            chat::chat_noti noti;
            noti.set_player_id(p.id);
            noti.set_name(p.name);
            noti.set_text(req.text());
            auto line = std::make_shared<const std::vector<char>>(wirecore::lpn::encode_message(noti));
            const std::size_t owner = svc.shared_.room_owner(p.room_id);
            asio::post(svc.shared_.shard(owner).executor(),
                       [&target = svc.shared_.service(owner), room_id = p.room_id, k = k, line = std::move(line)]
                       {
                           target.owner_line(room_id, k, line);
                       });
            return;
        }
        reply(res);
    }

    void on_join_room_req(const chat::join_room_req& req)
    {
        chat::join_room_res res;
        if (!p.logged_in())
        {
            res.set_error_code_(nserror::NOT_LOGGED_IN);
        }
        else if (req.room_id() < 1)
        {
            res.set_error_code_(nserror::INVALID_ROOM);
        }
        else if (p.room != player::room_state::none)
        {
            res.set_error_code_(nserror::ALREADY_IN_ROOM);
        }
        else
        {
            p.room = player::room_state::joining;
            p.room_id = req.room_id();
            p.ticket = ++svc.next_serial_;
            p.left_noti = member_noti(false);
            const std::size_t owner = svc.shared_.room_owner(p.room_id);
            asio::post(svc.shared_.shard(owner).executor(),
                       [&target = svc.shared_.service(owner), room_id = p.room_id, k = k, ticket = p.ticket,
                        from = svc.index_, joined = member_noti(true)]
                       {
                           target.owner_join(room_id, k, ticket, from, joined);
                       });
            return;
        }
        reply(res);
    }

    // The session is out of the local list before leave_room_res is queued, so nothing of the room follows the reply.
    // leave_room_res를 큐에 넣기 전에 세션은 로컬 목록에서 빠진다. 그래서 답 뒤에 방의 것은 오지 않는다.
    void on_leave_room_req(const chat::leave_room_req&)
    {
        chat::leave_room_res res;
        if (!p.logged_in())
        {
            res.set_error_code_(nserror::NOT_LOGGED_IN);
        }
        else if (p.room != player::room_state::joined)
        {
            res.set_error_code_(nserror::NOT_IN_ROOM);
        }
        else
        {
            svc.leave_room(k, p);
            res.set_error_code_(nserror::SUCCESS);
        }
        reply(res);
    }

    void on_room_list_req(const chat::room_list_req&)
    {
        if (!p.logged_in())
        {
            chat::room_list_res res;
            res.set_error_code_(nserror::NOT_LOGGED_IN);
            reply(res);
            return;
        }
        svc.list_rooms(k, p);
    }
};

// The rooms gathered for one room_list_req. Touched only on the asker's shard, so it needs no lock and no atomic.
// room_list_req 하나를 위해 모은 방. 묻는 세션의 샤드에서만 만지므로 락도 atomic도 필요 없다.
struct chat_service::room_gather
{
    wirecore::session_key k;
    std::uint64_t epoch = 0;
    std::size_t pending = 0;
    std::vector<chat_rooms::room_count> rooms;
};

chat_service::chat_service(chat_shared& shared, std::size_t shard_index)
    : shared_(shared),
      index_(shard_index)
{
    lobby_.regist(&call::on_login_req);
    lobby_.regist(&call::on_chat_req);
    lobby_.regist(&call::on_join_room_req);
    lobby_.regist(&call::on_leave_room_req);
    lobby_.regist(&call::on_room_list_req);
}

chat_service::~chat_service() = default;

wirecore::backend_shard& chat_service::home()
{
    return shared_.shard(index_);
}

std::unique_ptr<wirecore::service_session> chat_service::on_open(wirecore::backend_shard&,
                                                                 const wirecore::session_key& k)
{
    auto made = std::make_unique<player>();
    made->epoch = ++next_serial_;
    players_[k] = made.get();
    return made;
}

void chat_service::on_data(wirecore::backend_shard& shard, const wirecore::session_key& k, wirecore::service_session* s,
                           std::span<const char> payload)
{
    call c{*this, k, *static_cast<player*>(s)};
    std::uint32_t msgid = 0;
    const wirecore::lpn::dispatch_result r = lobby_.dispatch(c, payload, &msgid);
    switch (r)
    {
    case wirecore::lpn::dispatch_result::ok:
    {
        break;
    }
    // A message this server does not know, or one missing a required field, is the client's problem, not a broken
    // stream: drop it and keep the session.
    //
    // 이 서버가 모르는 메시지나 required 필드가 빠진 메시지는 클라이언트의 문제이지 스트림이 깨진 것이 아니다.
    // 버리고 세션은 유지한다.
    case wirecore::lpn::dispatch_result::unknown_msgid:
    case wirecore::lpn::dispatch_result::not_initialized:
    {
        server_log.warn("[chat ", key_text(k), "] dropped message: ", wirecore::lpn::to_string(r), " msgid=", msgid,
                        ' ', lobby_.name_of(msgid));
        break;
    }
    // Bytes that do not parse mean the peer is not our client: CLOSE ends its connection at the gateway.
    // 파싱되지 않는 바이트는 상대가 우리 클라이언트가 아니라는 뜻이다. CLOSE가 gateway에서 그 연결을 끝낸다.
    case wirecore::lpn::dispatch_result::too_short:
    case wirecore::lpn::dispatch_result::parse_error:
    {
        server_log.warn("[chat ", key_text(k), "] malformed message: ", wirecore::lpn::to_string(r));
        shard.close_session(k);
        break;
    }
    }
}

void chat_service::on_detach(wirecore::backend_shard&, const wirecore::session_key& k, wirecore::service_session* s)
{
    auto& p = *static_cast<player*>(s);
    drop_room(k, p);
    p.epoch = ++next_serial_;
    if (p.logged_in())
    {
        server_log.info("[chat ", key_text(k), "] disconnected: id=", p.id, " name=", p.name);
    }
}

void chat_service::on_close(wirecore::backend_shard&, const wirecore::session_key& k, wirecore::service_session* s,
                            wirecore::close_reason why)
{
    if (s != nullptr)
    {
        auto& p = *static_cast<player*>(s);
        drop_room(k, p);
        if (p.logged_in())
        {
            server_log.info("[chat ", key_text(k), "] logged out: id=", p.id, " name=", p.name, " (", reason_text(why),
                            ")");
        }
    }
    players_.erase(k);
}

// A join in flight is left too: the leave goes to the owner after the join, from the same shard, so the owner takes
// the session out again and the others get one left notice for its joined notice. join_done then finds the session
// no longer waiting. The owner therefore never sees a key join twice without a leave between.
//
// 진행 중인 입장도 나간다. 퇴장은 같은 샤드에서 입장 뒤에 맡은 샤드로 가므로, 맡은 샤드는 세션을 다시 빼고 다른
// 멤버는 입장 알림 하나에 퇴장 알림 하나를 받는다. 그러면 join_done은 세션이 더 기다리지 않음을 본다. 그래서 맡은
// 샤드는 한 키가 사이에 퇴장 없이 두 번 들어오는 것을 보지 않는다.
void chat_service::drop_room(const wirecore::session_key& k, player& p)
{
    if (p.room != player::room_state::none)
    {
        leave_room(k, p);
    }
}

void chat_service::leave_room(const wirecore::session_key& k, player& p)
{
    if (p.room == player::room_state::joined)
    {
        rooms_.local_remove(p.room_id, k);
    }
    const std::size_t owner = shared_.room_owner(p.room_id);
    asio::post(shared_.shard(owner).executor(),
               [&target = shared_.service(owner), room_id = p.room_id, k, ticket = p.ticket, left = p.left_noti]
               {
                   target.owner_leave(room_id, k, ticket, left);
               });
    server_log.debug("[chat ", key_text(k), "] left room ", p.room_id);
    p.room = player::room_state::none;
    p.room_id = 0;
    p.left_noti.reset();
}

// ---- on the owner of the room ----

// The answer is posted to the joiner's shard after the joined notice, and posts between two shards keep their order,
// so the answer reaches it before any later message of the room. A joiner on this shard is answered at once: a post to
// itself would let a line handled meanwhile miss a member already counted.
//
// 답은 입장 알림 뒤에 입장하는 세션의 샤드로 post한다. 두 샤드 사이의 post는 순서를 지키므로, 답은 방의 그 뒤
// 메시지보다 먼저 닿는다. 이 샤드에 사는 세션에는 바로 답한다. 자기 자신에게 post하면 그 사이에 처리한 줄이 이미 센
// 멤버를 놓칠 수 있다.
void chat_service::owner_join(std::int32_t room_id, wirecore::session_key k, std::uint64_t ticket, std::size_t from,
                              payload_ptr joined_noti)
{
    const chat_rooms::join_result r =
        rooms_.join(room_id, k, ticket, from, shared_.options().max_members, shared_.shard_count());
    if (r.added)
    {
        fan_out(room_id, joined_noti, &k);
    }
    if (from == index_)
    {
        join_done(k, ticket, room_id, r.members);
        return;
    }
    asio::post(shared_.shard(from).executor(),
               [&target = shared_.service(from), k, ticket, room_id, members = r.members]
               {
                   target.join_done(k, ticket, room_id, members);
               });
}

void chat_service::owner_leave(std::int32_t room_id, wirecore::session_key k, std::uint64_t ticket,
                               payload_ptr left_noti)
{
    if (rooms_.leave(room_id, k, ticket))
    {
        fan_out(room_id, left_noti, &k);
    }
}

void chat_service::owner_line(std::int32_t room_id, wirecore::session_key k, payload_ptr line)
{
    if (rooms_.has(room_id, k))
    {
        fan_out(room_id, line, nullptr);
    }
}

// One post per shard with members, not one per member, so each shard sees the room's messages in the owner's order.
// The owner's own members get them with a plain call.
//
// 멤버마다가 아니라 멤버가 있는 샤드마다 post 하나다. 그래서 각 샤드는 방의 메시지를 맡은 샤드의 순서대로 본다.
// 맡은 샤드 자신의 멤버는 그냥 호출로 받는다.
// `except` is defensive: the member a join or leave names is never in a local list at that point.
// `except`는 방어용이다. 입장이나 퇴장이 가리키는 멤버는 그 시점에 어느 로컬 목록에도 없다.
void chat_service::fan_out(std::int32_t room_id, const payload_ptr& msg, const wirecore::session_key* except)
{
    const std::vector<std::uint32_t>* per_shard = rooms_.shards_of(room_id);
    if (per_shard == nullptr)
    {
        return;
    }
    for (std::size_t i = 0; i < per_shard->size(); ++i)
    {
        if ((*per_shard)[i] == 0)
        {
            continue;
        }
        if (i == index_)
        {
            local_fan_out(room_id, msg, except);
            continue;
        }
        std::optional<wirecore::session_key> skip;
        if (except != nullptr)
        {
            skip = *except;
        }
        asio::post(shared_.shard(i).executor(),
                   [&target = shared_.service(i), room_id, msg, skip]
                   {
                       target.local_fan_out(room_id, msg, skip ? &*skip : nullptr);
                   });
    }
}

// ---- on a shard with members ----

void chat_service::local_fan_out(std::int32_t room_id, const payload_ptr& msg, const wirecore::session_key* except)
{
    rooms_.multicast(home(), room_id, *msg, except);
}

// ---- back on the joiner's shard ----

// A session that closed, detached, or was replaced while joining no longer waits for this answer; drop_room already
// sent its leave to the owner.
//
// 입장 중에 닫혔거나, detach됐거나, 교체된 세션은 이 답을 더 기다리지 않는다. drop_room이 이미 맡은 샤드에 퇴장을
// 보냈다.
void chat_service::join_done(wirecore::session_key k, std::uint64_t ticket, std::int32_t room_id, std::size_t members)
{
    const auto it = players_.find(k);
    player* p = it == players_.end() ? nullptr : it->second;
    if (p == nullptr || p->ticket != ticket || p->room != player::room_state::joining)
    {
        server_log.debug("[chat ", key_text(k), "] answer to an abandoned join of room ", room_id, " dropped");
        return;
    }
    chat::join_room_res res;
    if (members == 0)
    {
        p->room = player::room_state::none;
        p->room_id = 0;
        p->left_noti.reset();
        res.set_error_code_(nserror::ROOM_FULL);
    }
    else
    {
        p->room = player::room_state::joined;
        rooms_.local_add(room_id, k);
        res.set_error_code_(nserror::SUCCESS);
        res.set_room_id(room_id);
        res.set_member_count(static_cast<std::int32_t>(members));
        server_log.debug("[chat ", key_text(k), "] joined room ", room_id, " (", members, " members)");
    }
    home().send_data(k, wirecore::lpn::encode_message(res));
}

// ---- room list ----

// Each shard answers with a post back to the asker's shard, where the parts are gathered.
// 각 샤드는 묻는 세션의 샤드로 post해서 답하고, 그곳에서 조각을 모은다.
void chat_service::list_rooms(const wirecore::session_key& k, player& p)
{
    auto g = std::make_shared<room_gather>();
    g->k = k;
    g->epoch = p.epoch;
    g->pending = shared_.shard_count();
    for (std::size_t i = 0; i < shared_.shard_count(); ++i)
    {
        asio::post(shared_.shard(i).executor(),
                   [&source = shared_.service(i), &asker = *this, g]
                   {
                       asio::post(asker.home().executor(),
                                  [&asker, g, part = source.rooms_.counts()]() mutable
                                  {
                                      asker.list_part(g, std::move(part));
                                  });
                   });
    }
}

void chat_service::list_part(const std::shared_ptr<room_gather>& g, std::vector<chat_rooms::room_count> part)
{
    g->rooms.insert(g->rooms.end(), part.begin(), part.end());
    if (--g->pending != 0)
    {
        return;
    }
    const auto it = players_.find(g->k);
    if (it == players_.end() || it->second->epoch != g->epoch)
    {
        return;
    }
    std::sort(g->rooms.begin(), g->rooms.end(),
              [](const chat_rooms::room_count& a, const chat_rooms::room_count& b)
              {
                  return a.room_id < b.room_id;
              });
    chat::room_list_res res;
    res.set_error_code_(nserror::SUCCESS);
    for (const chat_rooms::room_count& r : g->rooms)
    {
        chat::room_info* info = res.add_rooms();
        info->set_room_id(r.room_id);
        info->set_member_count(static_cast<std::int32_t>(r.members));
    }
    res.set_max_members(static_cast<std::int32_t>(shared_.options().max_members));
    home().send_data(g->k, wirecore::lpn::encode_message(res));
}
