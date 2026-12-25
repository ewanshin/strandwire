#include "ServerLib/lobby_service.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "ServerLib/server_log.h"
#include "ServerLib/session.h"
#include "ServerLib/session_manager.h"
#include "chat.pb.h"
#include "common/lpn/frame.h"
#include "common/lpn/frame_io.h"
#include "common/lpn/msgid.h"
#include "common/utf8.h"
#include "error_code.pb.h"

namespace
{

constexpr std::size_t MAX_NAME_BYTES = 64;
constexpr auto LOBBY = static_cast<std::uint8_t>(lpn::tunnel::lobby);

// Handlers run on the session's shard thread, so they may read and write the session freely. They
// must not touch other sessions directly; the only cross-session paths are the room calls of
// session_manager. Each request always gets exactly one reply on the same tunnel, success or not.
//
// 핸들러는 세션의 샤드 스레드에서 실행되므로 세션을 자유롭게 읽고 쓸 수 있다. 다른 세션을 직접
// 건드리면 안 된다. 세션 간 경로는 session_manager의 방 호출뿐이다.
// 모든 요청은 성공이든 아니든 같은 터널로 정확히 하나의 응답을 받는다.

// One encoded LOBBY packet shared by every recipient. All sessions are bound to the same server sid.
// 모든 수신자가 공유하는 인코딩된 LOBBY 패킷 하나. 모든 세션이 같은 서버 sid에 바인딩되어 있다.
lpn::shared_buffer encode_shared(session& s, const google::protobuf::Message& msg)
{
    return lpn::make_shared_buffer(
        lpn::make_tunnel(LOBBY, lpn::packet_type::data, s.tunnel_sid(LOBBY), lpn::encode_message(msg)));
}

lpn::shared_buffer member_noti(session& s, bool joined)
{
    chat::room_member_noti noti;
    noti.set_player_id(s.player_id());
    noti.set_name(s.name());
    noti.set_joined(joined);
    return encode_shared(s, noti);
}

// login_req: claim a player id for this connection. The name is the only input and is checked
// here because protobuf lets non-UTF-8 strings through in proto2.
//
// login_req: 이 연결에 플레이어 id를 요구한다. 이름이 유일한 입력이고 여기서 검사한다.
// proto2에서 protobuf는 UTF-8이 아닌 문자열을 통과시키기 때문이다.
void on_login_req(session& s, const chat::login_req& req)
{
    chat::login_res res;
    if (s.logged_in())
    {
        res.set_error_code_(nserror::ALREADY_LOGGED_IN);
    }
    else if (req.name().empty() || req.name().size() > MAX_NAME_BYTES || !utf8::is_valid(req.name()))
    {
        res.set_error_code_(nserror::INVALID_NAME);
    }
    else
    {
        const std::int32_t pid = s.manager().next_player_id();
        s.set_player(pid, req.name());
        res.set_error_code_(nserror::SUCCESS);
        res.set_player_id(pid);
        server_log.info("[session ", s.id(), "] login ok: id=", pid, " name=", s.name());
    }
    s.send_message(lpn::tunnel::lobby, res);
}

// chat_req: reply chat_res to the sender, then send a chat_noti to every member of the sender's room,
// the sender included. The sender's name comes from the session, never from the request, so it
// cannot be spoofed.
//
// chat_req: 보낸 쪽에 chat_res를 답하고, 보낸 쪽 방의 모든 멤버에게 (보낸 쪽 포함) chat_noti를
// 보낸다. 보낸 쪽 이름은 요청이 아니라 세션에서 가져오므로 위조할 수 없다.
void on_chat_req(session& s, const chat::chat_req& req)
{
    chat::chat_res res;
    if (!s.logged_in())
    {
        res.set_error_code_(nserror::NOT_LOGGED_IN);
        s.send_message(lpn::tunnel::lobby, res);
        return;
    }
    if (s.room() != session::room_status::joined)
    {
        res.set_error_code_(nserror::NOT_IN_ROOM);
        s.send_message(lpn::tunnel::lobby, res);
        return;
    }
    // Never send bytes that are not UTF-8: every receiver's protobuf would complain, and non-C++
    // clients could fail to decode the string at all.
    //
    // UTF-8이 아닌 바이트는 절대 보내지 않는다. 모든 수신자의 protobuf가 불평하고, C++가 아닌
    // 클라이언트는 문자열을 아예 디코딩하지 못할 수 있다.
    if (!utf8::is_valid(req.text()))
    {
        res.set_error_code_(nserror::INVALID_TEXT);
        s.send_message(lpn::tunnel::lobby, res);
        return;
    }
    res.set_error_code_(nserror::SUCCESS);
    s.send_message(lpn::tunnel::lobby, res);

    chat::chat_noti noti;
    noti.set_player_id(s.player_id());
    noti.set_name(s.name());
    noti.set_text(req.text());
    s.manager().room_send(s, encode_shared(s, noti));
}

// The owner's answer to join_room_req, back on the session's shard.
// join_room_req에 대한 맡은 샤드의 답. 세션의 샤드로 돌아와서 실행된다.
void on_join_done(session& s, std::int32_t room_id, std::size_t member_count)
{
    chat::join_room_res res;
    if (member_count == 0)
    {
        res.set_error_code_(nserror::ROOM_FULL);
    }
    else
    {
        res.set_error_code_(nserror::SUCCESS);
        res.set_room_id(room_id);
        res.set_member_count(static_cast<std::int32_t>(member_count));
        server_log.debug("[session ", s.id(), "] joined room ", room_id, " (", member_count, " members)");
    }
    s.send_message(lpn::tunnel::lobby, res);
}

// join_room_req: the answer comes later, from on_join_done(), once the room's owner has counted the
// session in or found the room full.
//
// join_room_req: 답은 나중에 on_join_done()에서 온다. 방을 맡은 샤드가 세션을 넣었거나 방이 가득
// 찼다고 확인한 뒤다.
void on_join_room_req(session& s, const chat::join_room_req& req)
{
    chat::join_room_res res;
    if (!s.logged_in())
        res.set_error_code_(nserror::NOT_LOGGED_IN);
    else if (req.room_id() < 1)
        res.set_error_code_(nserror::INVALID_ROOM);
    else if (s.room() != session::room_status::none)
        res.set_error_code_(nserror::ALREADY_IN_ROOM);
    else
    {
        s.manager().join_room(s.shared_from_this(), req.room_id(), member_noti(s, true), member_noti(s, false),
                              &on_join_done);
        return;
    }
    s.send_message(lpn::tunnel::lobby, res);
}

// leave_room_req: the session is out of the room before leave_room_res is queued, so no chat_noti
// from the room follows the reply.
//
// leave_room_req: leave_room_res를 큐에 넣기 전에 세션은 방에서 빠진다. 그래서 응답 뒤에 그 방의
// chat_noti가 오지 않는다.
void on_leave_room_req(session& s, const chat::leave_room_req&)
{
    chat::leave_room_res res;
    if (!s.logged_in())
        res.set_error_code_(nserror::NOT_LOGGED_IN);
    else if (s.room() != session::room_status::joined)
        res.set_error_code_(nserror::NOT_IN_ROOM);
    else
    {
        server_log.debug("[session ", s.id(), "] left room ", s.room_id());
        s.manager().leave_room(s);
        res.set_error_code_(nserror::SUCCESS);
    }
    s.send_message(lpn::tunnel::lobby, res);
}

// The gathered rooms, back on the session's shard.
// 모은 방 목록. 세션의 샤드로 돌아와서 실행된다.
void on_room_list_done(session& s, const std::vector<shard::room_count>& rooms)
{
    chat::room_list_res res;
    res.set_error_code_(nserror::SUCCESS);
    for (const shard::room_count& r : rooms)
    {
        chat::room_info* info = res.add_rooms();
        info->set_room_id(r.room_id);
        info->set_member_count(static_cast<std::int32_t>(r.members));
    }
    res.set_max_members(static_cast<std::int32_t>(s.context().max_room_members));
    s.send_message(lpn::tunnel::lobby, res);
}

// room_list_req: the answer comes later, from on_room_list_done(), once every shard has listed the rooms it owns.
// room_list_req: 답은 나중에 on_room_list_done()에서 온다. 모든 샤드가 맡은 방을 알려 준 뒤다.
void on_room_list_req(session& s, const chat::room_list_req&)
{
    if (!s.logged_in())
    {
        chat::room_list_res res;
        res.set_error_code_(nserror::NOT_LOGGED_IN);
        s.send_message(lpn::tunnel::lobby, res);
        return;
    }
    s.manager().list_rooms(s.shared_from_this(), &on_room_list_done);
}

} // namespace

// The msgid of each handler is derived from its parameter type (chat.login_req etc.), so this is
// the whole registration: no id table to keep in sync with chat.proto.
//
// 각 핸들러의 msgid는 매개변수 타입(chat.login_req 등)에서 유도되므로 이것이 등록의 전부다.
// chat.proto와 맞춰 둘 id 표가 없다.
void register_lobby_handlers(lpn::message_dispatcher<session>& dispatcher)
{
    dispatcher.regist(&on_login_req);
    dispatcher.regist(&on_chat_req);
    dispatcher.regist(&on_join_room_req);
    dispatcher.regist(&on_leave_room_req);
    dispatcher.regist(&on_room_list_req);
}
