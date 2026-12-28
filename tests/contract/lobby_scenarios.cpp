// The scenarios of lobby_scenarios.h. A comment above each check group names the row of docs/protocol.md section 8
// it covers.
//
// lobby_scenarios.h의 시나리오. 확인 묶음 위의 주석이 그것이 덮는 docs/protocol.md 8절의 행을 가리킨다.

#include "tests/contract/lobby_scenarios.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "chat.pb.h"
#include "error_code.pb.h"
#include "tests/lobby_client.h"
#include "wirecore/lpn/msgid.h"
#include "wirecore/lpn/wire.h"

// Records a failure and goes on, so one run shows every difference.
// 실패를 기록하고 계속한다. 그래서 한 번의 실행이 모든 차이를 보여 준다.
#define EXPECT(cond)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::cerr << __FILE__ << ":" << __LINE__ << " CHECK failed: " #cond "\n";                                  \
            ++failures;                                                                                                \
        }                                                                                                              \
    }                                                                                                                  \
    while (0)

#define EXPECT_EQ(actual, expected)                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        const auto a_ = (actual);                                                                                      \
        const auto e_ = (expected);                                                                                    \
        if (!(a_ == e_))                                                                                               \
        {                                                                                                              \
            std::cerr << __FILE__ << ":" << __LINE__ << " CHECK failed: " #actual " is " << a_ << ", expected " << e_  \
                      << "\n";                                                                                         \
            ++failures;                                                                                                \
        }                                                                                                              \
    }                                                                                                                  \
    while (0)

using namespace std::chrono_literals;
using lobby_test::lobby_client;
using lobby_test::message;

namespace
{

int failures = 0;

// how long a closed tunnel stays closed before it is reopened
// 닫은 터널을 다시 열기까지 기다리는 시간
constexpr std::chrono::milliseconds REOPEN_DELAY{300};

// between two tries of a race
// 경합을 다시 시도하기 전의 쉼
constexpr std::chrono::milliseconds SETTLE{15};

// A pause of the same length on every platform. It spins: Windows sleeps in timer ticks of about 15.6 ms, so a sleep
// there can take two or more times what was asked.
//
// 어느 플랫폼에서나 길이가 같은 쉼. spin한다. Windows는 약 15.6 ms의 타이머 tick 단위로 자므로, 거기서는 sleep이
// 부탁한 것의 두 배 이상 걸릴 수 있다.
void pause_for(std::chrono::milliseconds d)
{
    const auto end = std::chrono::steady_clock::now() + d;
    while (std::chrono::steady_clock::now() < end)
    {
        std::this_thread::yield();
    }
}

// Shared by every client: the scenarios run on one thread (tests/lobby_client.h).
// 모든 클라이언트가 함께 쓴다. 시나리오는 한 스레드에서 돈다(tests/lobby_client.h).
asio::io_context client_io;

// One client with its LOBBY tunnel open, and its login.
// LOBBY 터널을 연 클라이언트 하나와 그 로그인.
struct user
{
    explicit user(std::uint16_t port)
        : net(client_io, port)
    {
        net.open();
    }

    user(std::uint16_t port, const std::string& n)
        : user(port)
    {
        login(n);
    }

    void login(const std::string& n)
    {
        chat::login_req req;
        req.set_name(n);
        net.send(req);
        const auto res = net.expect<chat::login_res>();
        LOBBY_CHECK(res.error_code_() == nserror::SUCCESS);
        LOBBY_CHECK(res.has_player_id());
        id = res.player_id();
        name = n;
    }

    lobby_client net;
    std::int32_t id = 0;
    std::string name;
};

// ---- one request, one reply: the reply must be the next message ----
// ---- 요청 하나에 답 하나: 답은 다음 메시지여야 한다 ----

chat::login_res login_reply(user& u, const std::string& name)
{
    chat::login_req req;
    req.set_name(name);
    u.net.send(req);
    const auto res = u.net.expect<chat::login_res>();
    // player_id is there only on success
    // player_id는 성공일 때만 있다
    EXPECT_EQ(res.has_player_id(), res.error_code_() == nserror::SUCCESS);
    return res;
}

int login_code(user& u, const std::string& name)
{
    return login_reply(u, name).error_code_();
}

void send_join(user& u, std::int32_t room_id)
{
    chat::join_room_req req;
    req.set_room_id(room_id);
    u.net.send(req);
}

void send_chat(user& u, const std::string& text)
{
    chat::chat_req req;
    req.set_text(text);
    u.net.send(req);
}

int join_code(user& u, std::int32_t room_id)
{
    send_join(u, room_id);
    const auto res = u.net.expect<chat::join_room_res>();
    // room_id and member_count are there only on success
    // room_id와 member_count는 성공일 때만 있다
    EXPECT_EQ(res.has_room_id(), res.error_code_() == nserror::SUCCESS);
    EXPECT_EQ(res.has_member_count(), res.error_code_() == nserror::SUCCESS);
    return res.error_code_();
}

// A join that must succeed; returns the member count.
// 성공해야 하는 입장. 인원을 돌려준다.
int join(user& u, std::int32_t room_id)
{
    send_join(u, room_id);
    const auto res = u.net.expect<chat::join_room_res>();
    LOBBY_CHECK(res.error_code_() == nserror::SUCCESS);
    EXPECT_EQ(res.room_id(), room_id);
    return res.member_count();
}

int leave_code(user& u)
{
    u.net.send(chat::leave_room_req());
    return u.net.expect<chat::leave_room_res>().error_code_();
}

int chat_code(user& u, const std::string& text)
{
    send_chat(u, text);
    return u.net.expect<chat::chat_res>().error_code_();
}

// the room list as "id:count id:count"
// 방 목록을 "id:인원 id:인원"으로
std::string room_text(const chat::room_list_res& res)
{
    std::string out;
    for (const chat::room_info& r : res.rooms())
    {
        out += (out.empty() ? "" : " ") + std::to_string(r.room_id()) + ":" + std::to_string(r.member_count());
    }
    return out;
}

std::string rooms(user& u)
{
    u.net.send(chat::room_list_req());
    const auto res = u.net.expect<chat::room_list_res>();
    EXPECT_EQ(res.error_code_(), static_cast<int>(nserror::SUCCESS));
    EXPECT_EQ(res.max_members(), static_cast<int>(SCENARIO_MAX_MEMBERS));
    return room_text(res);
}

// Asks until the list is `expected`: for a departure that nobody is told about, or that another client made.
// 목록이 `expected`가 될 때까지 묻는다. 알림을 받는 사람이 없는 퇴장이나 다른 클라이언트의 퇴장에 쓴다.
void wait_rooms(user& u, const std::string& expected)
{
    const auto end = std::chrono::steady_clock::now() + lobby_test::ARRIVE;
    std::string now = rooms(u);
    while (now != expected && std::chrono::steady_clock::now() < end)
    {
        std::this_thread::sleep_for(10ms);
        now = rooms(u);
    }
    EXPECT_EQ(now, expected);
}

// Every scenario leaves the server without rooms for the next one.
// 모든 시나리오는 다음 시나리오를 위해 서버에 방을 남기지 않는다.
void wait_no_rooms(std::uint16_t port)
{
    user watcher(port, "watcher");
    wait_rooms(watcher, "");
}

// The next message of `to` is the notice that `who` joined or left.
// `to`의 다음 메시지는 `who`가 들어오거나 나갔다는 알림이다.
void member(user& to, const user& who, bool joined)
{
    const auto n = to.net.expect<chat::room_member_noti>();
    EXPECT_EQ(n.player_id(), who.id);
    EXPECT_EQ(n.name(), who.name);
    EXPECT_EQ(n.joined(), joined);
}

// The next message of `to` is `from`'s line.
// `to`의 다음 메시지는 `from`의 줄이다.
void line(user& to, const user& from, const std::string& text)
{
    const auto n = to.net.expect<chat::chat_noti>();
    EXPECT_EQ(n.player_id(), from.id);
    EXPECT_EQ(n.name(), from.name);
    EXPECT_EQ(n.text(), text);
}

// A room packet (chat_noti or room_member_noti) as text, so whole sequences can be compared.
// 방 패킷(chat_noti나 room_member_noti)을 글자로. 그래서 순서 전체를 비교할 수 있다.
std::string noti_text(const message& m)
{
    if (m.is<chat::chat_noti>())
    {
        const auto n = m.as<chat::chat_noti>();
        return "chat " + std::to_string(n.player_id()) + " " + n.name() + " " + n.text();
    }
    const auto n = m.as<chat::room_member_noti>();
    return (n.joined() ? "joined " : "left ") + std::to_string(n.player_id()) + " " + n.name();
}

// At most one message, the answer M: what may arrive for a request before its tunnel closes.
// 많아야 답 M 하나. 터널이 닫히기 전에 요청에 대해 올 수 있는 것이다.
template <class M>
void expect_at_most_answer(const std::vector<message>& got)
{
    EXPECT(got.size() <= 1);
    for (const message& m : got)
    {
        EXPECT(m.is<M>());
    }
}

// ---- the reply table ----
// ---- 답 표 ----

// login_req: the three rows, and every other request before login. Runs first, on a fresh server.
// login_req: 세 행, 그리고 로그인 전의 다른 모든 요청. 새 서버에서 가장 먼저 돈다.
void login_rows(const lobby_endpoint& e)
{
    user a(e.port);

    // chat_req / join_room_req / leave_room_req / room_list_req: before login -> NOT_LOGGED_IN
    // 로그인 전 -> NOT_LOGGED_IN
    EXPECT_EQ(chat_code(a, "early"), static_cast<int>(nserror::NOT_LOGGED_IN));
    EXPECT_EQ(join_code(a, 7), static_cast<int>(nserror::NOT_LOGGED_IN));
    EXPECT_EQ(join_code(a, 0), static_cast<int>(nserror::NOT_LOGGED_IN));
    EXPECT_EQ(leave_code(a), static_cast<int>(nserror::NOT_LOGGED_IN));
    a.net.send(chat::room_list_req());
    const auto list = a.net.expect<chat::room_list_res>();
    EXPECT_EQ(list.error_code_(), static_cast<int>(nserror::NOT_LOGGED_IN));
    EXPECT_EQ(list.rooms_size(), 0);
    EXPECT(!list.has_max_members());

    // login_req: name empty, over 64 bytes, or not UTF-8 -> INVALID_NAME
    // 이름이 비었거나, 64바이트를 넘거나, UTF-8이 아님 -> INVALID_NAME
    EXPECT_EQ(login_code(a, ""), static_cast<int>(nserror::INVALID_NAME));
    EXPECT_EQ(login_code(a, std::string(65, 'n')), static_cast<int>(nserror::INVALID_NAME));
    EXPECT_EQ(login_code(a, "\xBE\xC8\xB3\xE7"), static_cast<int>(nserror::INVALID_NAME)); // CP949

    // login_req: otherwise -> SUCCESS with player_id, which starts at 1 and increases. 64 bytes is allowed.
    // 그 밖에는 -> SUCCESS와 player_id. player_id는 1부터 늘어난다. 64바이트는 허용한다.
    const auto first = login_reply(a, std::string(64, 'n'));
    EXPECT_EQ(first.error_code_(), static_cast<int>(nserror::SUCCESS));
    EXPECT_EQ(first.player_id(), 1);
    user b(e.port, "\xEC\x95\x88\xEB\x85\x95"); // "안녕" in UTF-8 / UTF-8의 "안녕"
    EXPECT(b.id > first.player_id());

    // login_req: already logged in -> ALREADY_LOGGED_IN, whatever the name
    // 이미 로그인함 -> 이름과 상관없이 ALREADY_LOGGED_IN
    EXPECT_EQ(login_code(a, "again"), static_cast<int>(nserror::ALREADY_LOGGED_IN));
    EXPECT_EQ(login_code(a, ""), static_cast<int>(nserror::ALREADY_LOGGED_IN));
}

// Outside a room, then in rooms of two owner shards: every error row, the cap, chat scoped to the room, the list
// from in and out of a room.
//
// 방 밖에서, 그다음 맡은 샤드가 다른 두 방에서: 모든 오류 행, 상한, 방 범위의 채팅, 방 안팎에서의 목록.
void room_rows(const lobby_endpoint& e)
{
    user a(e.port, "a");
    user b(e.port, "b");
    user c(e.port, "c");
    user d(e.port, "d");
    user f(e.port, "f");

    // join_room_req: room_id < 1 -> INVALID_ROOM
    EXPECT_EQ(join_code(a, 0), static_cast<int>(nserror::INVALID_ROOM));
    EXPECT_EQ(join_code(a, -1), static_cast<int>(nserror::INVALID_ROOM));
    EXPECT_EQ(join_code(a, std::numeric_limits<std::int32_t>::min()), static_cast<int>(nserror::INVALID_ROOM));
    // leave_room_req / chat_req: not in a room -> NOT_IN_ROOM, also for text that is not UTF-8
    // 방에 없음 -> NOT_IN_ROOM. UTF-8이 아닌 텍스트도 같다
    EXPECT_EQ(leave_code(a), static_cast<int>(nserror::NOT_IN_ROOM));
    EXPECT_EQ(chat_code(a, "nobody"), static_cast<int>(nserror::NOT_IN_ROOM));
    EXPECT_EQ(chat_code(a, "\xBE\xC8"), static_cast<int>(nserror::NOT_IN_ROOM));
    // room_list_req: not in a room, no rooms
    // 방 밖, 방 없음
    EXPECT_EQ(rooms(a), std::string());

    // join_room_req: otherwise -> SUCCESS with the count, the joiner included; joined=true to the others
    // 그 밖에는 -> 입장하는 쪽을 포함한 인원과 SUCCESS. 다른 멤버에게 joined=true
    EXPECT_EQ(join(a, 7), 1);
    // join_room_req: in a room -> ALREADY_IN_ROOM; room_id < 1 is checked first
    // 방에 있음 -> ALREADY_IN_ROOM. room_id < 1을 먼저 검사한다
    EXPECT_EQ(join_code(a, 8), static_cast<int>(nserror::ALREADY_IN_ROOM));
    EXPECT_EQ(join_code(a, 7), static_cast<int>(nserror::ALREADY_IN_ROOM));
    EXPECT_EQ(join_code(a, 0), static_cast<int>(nserror::INVALID_ROOM));
    EXPECT_EQ(join(b, 7), 2);
    member(a, b, true);
    EXPECT_EQ(join(c, 7), 3);
    member(a, c, true);
    member(b, c, true);
    // join_room_req: the room has max_members members -> ROOM_FULL, and the session stays outside
    // 방이 가득 참 -> ROOM_FULL, 세션은 방 밖에 남는다
    EXPECT_EQ(join_code(d, 7), static_cast<int>(nserror::ROOM_FULL));
    EXPECT_EQ(chat_code(d, "outside"), static_cast<int>(nserror::NOT_IN_ROOM));
    EXPECT_EQ(leave_code(d), static_cast<int>(nserror::NOT_IN_ROOM));
    EXPECT_EQ(join(d, 8), 1);
    EXPECT_EQ(join(f, 8), 2);
    member(d, f, true);

    // chat_req: otherwise -> chat_res, then chat_noti to the sender's room, the sender included
    // 그 밖에는 -> chat_res, 그다음 보낸 쪽을 포함한 방 전체에 chat_noti
    EXPECT_EQ(chat_code(a, "in 7"), static_cast<int>(nserror::SUCCESS));
    for (user* u : {&a, &b, &c})
    {
        line(*u, a, "in 7");
    }
    EXPECT_EQ(chat_code(f, "in 8"), static_cast<int>(nserror::SUCCESS));
    line(d, f, "in 8");
    line(f, f, "in 8");
    // UTF-8 Korean goes through unchanged, and so does an empty line
    // UTF-8 한국어는 그대로 통과하고, 빈 줄도 그렇다
    for (const std::string& text : {std::string("\xEC\x95\x88\xEB\x85\x95"), std::string()})
    {
        EXPECT_EQ(chat_code(b, text), static_cast<int>(nserror::SUCCESS));
        for (user* u : {&a, &b, &c})
        {
            line(*u, b, text);
        }
    }
    // chat_req: not UTF-8 -> INVALID_TEXT, nothing sent to the room
    // UTF-8이 아님 -> INVALID_TEXT, 방에 아무것도 보내지 않는다
    EXPECT_EQ(chat_code(a, "\xBE\xC8\xB3\xE7"), static_cast<int>(nserror::INVALID_TEXT));
    for (user* u : {&a, &b, &c, &d, &f})
    {
        u->net.expect_quiet(50ms);
    }

    // room_list_req: otherwise, in a room or not -> the rooms in room_id order
    // 그 밖에는 방 안팎에서 -> room_id 순서의 방 목록
    EXPECT_EQ(rooms(f), std::string("7:3 8:2"));
    user outside(e.port, "outside");
    EXPECT_EQ(rooms(outside), std::string("7:3 8:2"));

    // leave_room_req: otherwise -> SUCCESS; joined=false to the remaining members, nothing more to the leaver
    // 그 밖에는 -> SUCCESS. 남은 멤버에게 joined=false, 나간 쪽에는 더 오지 않는다
    EXPECT_EQ(leave_code(b), static_cast<int>(nserror::SUCCESS));
    member(a, b, false);
    member(c, b, false);
    EXPECT_EQ(leave_code(b), static_cast<int>(nserror::NOT_IN_ROOM));
    EXPECT_EQ(chat_code(b, "gone"), static_cast<int>(nserror::NOT_IN_ROOM));
    EXPECT_EQ(chat_code(c, "after b"), static_cast<int>(nserror::SUCCESS));
    line(a, c, "after b");
    line(c, c, "after b");
    b.net.expect_quiet();

    // Ways out: closing the connection sends joined=false too, and frees the place
    // 나가는 방법: 연결을 끊어도 joined=false를 보내고 자리가 빈다
    EXPECT_EQ(join(b, 7), 3);
    member(a, b, true);
    member(c, b, true);
    c.net.close();
    member(a, c, false);
    member(b, c, false);

    // Rooms: the last member out removes the room, the next join creates it again
    // 마지막 멤버가 나가면 방이 없어지고, 다음 입장이 다시 만든다
    EXPECT_EQ(leave_code(d), static_cast<int>(nserror::SUCCESS));
    member(f, d, false);
    EXPECT_EQ(leave_code(f), static_cast<int>(nserror::SUCCESS));
    EXPECT_EQ(rooms(f), std::string("7:2"));
    EXPECT_EQ(join(f, 8), 1);
    f.net.close();
    wait_rooms(d, "7:2");

    // Ways out: DISCONNECT of the LOBBY tunnel
    // 나가는 방법: LOBBY 터널의 DISCONNECT
    a.net.disconnect();
    member(b, a, false);
    EXPECT_EQ(rooms(d), std::string("7:1"));
    b.net.close();
    wait_rooms(d, "");
}

// room_id at the edges of int32: the largest is a room like any other and sorts last.
// int32 끝의 room_id: 가장 큰 값도 다른 방과 같고 마지막에 정렬된다.
void room_id_limits(const lobby_endpoint& e)
{
    constexpr std::int32_t LAST = std::numeric_limits<std::int32_t>::max();
    user a(e.port, "a");
    user b(e.port, "b");
    user c(e.port, "c");
    EXPECT_EQ(join(a, LAST), 1);
    EXPECT_EQ(join(b, LAST), 2);
    member(a, b, true);
    EXPECT_EQ(chat_code(a, "far"), static_cast<int>(nserror::SUCCESS));
    line(a, a, "far");
    line(b, a, "far");
    EXPECT_EQ(join(c, 1), 1);
    EXPECT_EQ(rooms(c), "1:1 " + std::to_string(LAST) + ":2");
}

// Requests sent without waiting. While a join is not answered: join_room_req -> ALREADY_IN_ROOM; chat_req and
// leave_room_req answered before join_room_res -> NOT_IN_ROOM. Whether the server answers the join before it reads
// the next request is timing, so chat and leave are checked by the order of the two replies.
//
// 답을 기다리지 않고 보낸 요청. 입장의 답이 오기 전에는 join_room_req -> ALREADY_IN_ROOM, join_room_res보다 먼저
// 답한 chat_req와 leave_room_req -> NOT_IN_ROOM. 서버가 다음 요청을 읽기 전에 입장에 답하는지는 타이밍이므로,
// chat과 leave는 두 답의 순서로 확인한다.
void pipelined_requests(const lobby_endpoint& e)
{
    user u(e.port, "p");
    // several rooms, so that owners on the session's shard and on other shards are both met
    // 방 여럿. 그래서 맡은 샤드가 세션의 샤드인 경우와 아닌 경우를 모두 만난다
    for (std::int32_t room = 1; room <= 8; ++room)
    {
        // a second join: exactly one SUCCESS and one ALREADY_IN_ROOM
        // 두 번째 입장: SUCCESS 하나와 ALREADY_IN_ROOM 하나
        send_join(u, room);
        send_join(u, room + 100);
        int succeeded = 0;
        int refused = 0;
        for (int i = 0; i < 2; ++i)
        {
            const auto res = u.net.expect<chat::join_room_res>();
            succeeded += res.error_code_() == nserror::SUCCESS && res.room_id() == room;
            refused += res.error_code_() == nserror::ALREADY_IN_ROOM;
        }
        EXPECT_EQ(succeeded, 1);
        EXPECT_EQ(refused, 1);
        EXPECT_EQ(leave_code(u), static_cast<int>(nserror::SUCCESS));

        // chat right after the join
        // 입장 바로 뒤의 채팅
        send_join(u, room);
        send_chat(u, "soon");
        const message first = u.net.next();
        if (first.is<chat::chat_res>())
        {
            EXPECT_EQ(first.as<chat::chat_res>().error_code_(), static_cast<int>(nserror::NOT_IN_ROOM));
            EXPECT_EQ(u.net.expect<chat::join_room_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
        }
        else
        {
            EXPECT_EQ(first.as<chat::join_room_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
            EXPECT_EQ(u.net.expect<chat::chat_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
            line(u, u, "soon");
        }
        EXPECT_EQ(leave_code(u), static_cast<int>(nserror::SUCCESS));

        // leave right after the join
        // 입장 바로 뒤의 퇴장
        send_join(u, room);
        u.net.send(chat::leave_room_req());
        const message answer = u.net.next();
        if (answer.is<chat::leave_room_res>())
        {
            EXPECT_EQ(answer.as<chat::leave_room_res>().error_code_(), static_cast<int>(nserror::NOT_IN_ROOM));
            EXPECT_EQ(u.net.expect<chat::join_room_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
            EXPECT_EQ(leave_code(u), static_cast<int>(nserror::SUCCESS));
        }
        else
        {
            EXPECT_EQ(answer.as<chat::join_room_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
            EXPECT_EQ(u.net.expect<chat::leave_room_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
        }
    }
    u.net.expect_quiet();
}

// Two members chat at once while a third joins and leaves. Every member sees chat_noti and room_member_noti in the
// same order, each sender's lines in the order sent, chat_res before its own chat_noti, and nothing of the room
// before join_room_res or after leave_room_res.
//
// 두 멤버가 동시에 채팅하고 그동안 셋째가 들어왔다 나간다. 모든 멤버는 chat_noti와 room_member_noti를 같은
// 순서로, 보낸 쪽마다 보낸 순서대로, 자기 chat_noti보다 chat_res를 먼저 받고, join_room_res 전이나 leave_room_res
// 뒤에는 방의 것을 받지 않는다.
void ordering(const lobby_endpoint& e)
{
    constexpr int LINES = 40;
    constexpr int ROUNDS = 3;
    user a(e.port, "a");
    user b(e.port, "b");
    user d(e.port, "d"); // joins and leaves / 들어왔다 나간다
    join(a, 5);
    join(b, 5);
    member(a, b, true);

    std::vector<std::vector<std::string>> visits;
    for (int round = 0; round < ROUNDS; ++round)
    {
        const std::string tag = std::to_string(round) + "/";
        for (int i = 0; i < LINES / 2; ++i)
        {
            send_chat(a, tag + std::to_string(i));
            send_chat(b, tag + std::to_string(i));
        }
        send_join(d, 5);
        // the first message of d is join_room_res: nothing of the room comes before it
        // d의 첫 메시지는 join_room_res다. 방의 것은 그보다 먼저 오지 않는다
        EXPECT_EQ(d.net.expect<chat::join_room_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
        for (int i = LINES / 2; i < LINES; ++i)
        {
            send_chat(a, tag + std::to_string(i));
            send_chat(b, tag + std::to_string(i));
        }
        d.net.send(chat::leave_room_req());
        std::vector<std::string> seen;
        for (;;)
        {
            const message m = d.net.next();
            if (m.is<chat::leave_room_res>())
            {
                EXPECT_EQ(m.as<chat::leave_room_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
                break;
            }
            seen.push_back(noti_text(m));
        }
        visits.push_back(std::move(seen));
        d.net.expect_quiet();
    }

    // every line of both senders, and d's joins and leaves
    // 두 송신자의 모든 줄, 그리고 d의 입장과 퇴장
    constexpr std::size_t NOTICES = ROUNDS * (2 * LINES + 2);
    const auto collect = [](user& u, int own_lines)
    {
        std::vector<std::string> notices;
        int acked = 0;
        int echoed = 0;
        while (notices.size() < NOTICES || acked < own_lines)
        {
            const message m = u.net.next();
            if (m.is<chat::chat_res>())
            {
                EXPECT_EQ(m.as<chat::chat_res>().error_code_(), static_cast<int>(nserror::SUCCESS));
                ++acked;
                continue;
            }
            notices.push_back(noti_text(m));
            if (m.is<chat::chat_noti>() && m.as<chat::chat_noti>().player_id() == u.id)
            {
                // the reply to a line comes before the line itself
                // 줄에 대한 답은 줄보다 먼저 온다
                ++echoed;
                EXPECT(echoed <= acked);
            }
        }
        return notices;
    };
    const std::vector<std::string> at_a = collect(a, ROUNDS * LINES);
    const std::vector<std::string> at_b = collect(b, ROUNDS * LINES);
    EXPECT(at_a == at_b);

    for (const user* sender : {&a, &b})
    {
        const std::string prefix = "chat " + std::to_string(sender->id) + " " + sender->name + " ";
        std::size_t next = 0;
        std::vector<std::string> sent;
        for (int round = 0; round < ROUNDS; ++round)
        {
            for (int i = 0; i < LINES; ++i)
            {
                sent.push_back(prefix + std::to_string(round) + "/" + std::to_string(i));
            }
        }
        for (const std::string& n : at_a)
        {
            if (n.rfind(prefix, 0) == 0)
            {
                EXPECT(next < sent.size() && n == sent[next]);
                ++next;
            }
        }
        EXPECT_EQ(next, sent.size());
    }

    // what d saw in a visit is an unbroken run of what the members saw, from d's joined notice on
    // d가 한 번 방문하며 본 것은 멤버들이 본 것에서 d의 입장 알림 뒤부터 끊김 없이 이어지는 부분이다
    const std::string joined = "joined " + std::to_string(d.id) + " d";
    const std::string left = "left " + std::to_string(d.id) + " d";
    auto at = at_a.begin();
    for (const std::vector<std::string>& seen : visits)
    {
        at = std::find(at, at_a.end(), joined);
        const auto end = std::find(at, at_a.end(), left);
        const bool found = at != at_a.end() && end != at_a.end();
        EXPECT(found);
        if (!found)
        {
            break;
        }
        ++at;
        EXPECT(seen.size() <= static_cast<std::size_t>(end - at) && std::equal(seen.begin(), seen.end(), at));
        at = end;
    }
    for (user* u : {&a, &b, &d})
    {
        u->net.expect_quiet(50ms);
    }
}

// Closing the LOBBY tunnel and opening it again on the same connection within the linger time: the login stays,
// the room is left.
//
// linger 시간 안에 같은 연결에서 LOBBY 터널을 닫고 다시 연다. 로그인은 남고 방에서는 나간다.
void reopen(const lobby_endpoint& e)
{
    LOBBY_CHECK(e.linger >= 10 * REOPEN_DELAY);

    user a(e.port, "a");
    user b(e.port, "b");
    EXPECT_EQ(join(a, 10), 1);
    EXPECT_EQ(join(b, 10), 2);
    member(a, b, true);

    for (int round = 0; round < 2; ++round)
    {
        b.net.disconnect();
        member(a, b, false);
        EXPECT_EQ(chat_code(a, "while b is away"), static_cast<int>(nserror::SUCCESS));
        line(a, a, "while b is away");
        std::this_thread::sleep_for(REOPEN_DELAY);
        b.net.open();
        // nothing of the room reaches the reopened tunnel
        // 다시 연 터널에는 방의 것이 오지 않는다
        b.net.expect_quiet();
        EXPECT_EQ(login_code(b, "b2"), static_cast<int>(nserror::ALREADY_LOGGED_IN));
        EXPECT_EQ(leave_code(b), static_cast<int>(nserror::NOT_IN_ROOM));
        EXPECT_EQ(chat_code(b, "not in"), static_cast<int>(nserror::NOT_IN_ROOM));
        EXPECT_EQ(rooms(b), std::string("10:1"));
        // member() and line() check b's old player_id and name
        // member()와 line()은 b의 이전 player_id와 이름을 확인한다
        EXPECT_EQ(join(b, 10), 2);
        member(a, b, true);
        EXPECT_EQ(chat_code(b, "back"), static_cast<int>(nserror::SUCCESS));
        line(a, b, "back");
        line(b, b, "back");
    }

    // closed while a join may still be in flight: the session ends up outside the room, and the others get as many
    // left notices as joined notices
    //
    // 입장이 아직 진행 중일 수 있을 때 닫는다. 세션은 결국 방 밖에 있고, 다른 멤버는 입장 알림만큼 퇴장 알림을
    // 받는다
    EXPECT_EQ(leave_code(b), static_cast<int>(nserror::SUCCESS));
    member(a, b, false);
    send_join(b, 10);
    b.net.disconnect();
    // the answer to the join may have left before the tunnel closed; nothing else may follow
    // 입장의 답은 터널이 닫히기 전에 나갔을 수 있다. 그 밖의 것은 오면 안 된다
    expect_at_most_answer<chat::join_room_res>(b.net.take_queued());
    std::this_thread::sleep_for(REOPEN_DELAY);
    member(a, b, true);
    member(a, b, false);
    b.net.open();
    b.net.expect_quiet();
    EXPECT_EQ(chat_code(b, "still out"), static_cast<int>(nserror::NOT_IN_ROOM));
    EXPECT_EQ(rooms(b), std::string("10:1"));

    // a tunnel closed before login keeps nothing to log in with
    // 로그인 전에 닫은 터널에는 남는 로그인이 없다
    user f(e.port);
    f.net.disconnect();
    std::this_thread::sleep_for(REOPEN_DELAY);
    f.net.open();
    EXPECT_EQ(chat_code(f, "x"), static_cast<int>(nserror::NOT_LOGGED_IN));
    f.login("f");
}

// The LOBBY tunnel closed and opened again in the same write as a join, so the join may still be unanswered when the
// server reads both: the join is abandoned. The login stays, the session is in no room, and a member sees a joined
// notice with its left notice, or neither. Repeated, because it is a race between the join and the next frames.
//
// 입장과 같은 쓰기에서 LOBBY 터널을 닫고 다시 연다. 그래서 서버가 둘을 읽을 때 입장의 답이 아직 없을 수 있다. 그
// 입장은 버린다. 로그인은 남고, 세션은 어느 방에도 없으며, 멤버는 입장 알림과 퇴장 알림을 짝으로 받거나 둘 다 받지
// 않는다. 입장과 다음 프레임의 경합이므로 여러 번 한다.
void reopen_during_join(const lobby_endpoint& e)
{
    constexpr int TRIES = 500;
    user a(e.port, "a");
    user b(e.port, "b");
    EXPECT_EQ(join(a, 30), 1);

    int still_in = 0;
    // what reached b after a DISCONNECT answer, other than the replies b then asked for
    // DISCONNECT의 답 뒤에 b에 닿은 것 가운데 b가 그 뒤에 물은 것의 답이 아닌 것
    std::size_t stray = 0;
    for (int i = 0; i < TRIES; ++i)
    {
        chat::join_room_req req;
        req.set_room_id(30);
        expect_at_most_answer<chat::join_room_res>(b.net.send_then_reopen(req));
        send_chat(b, "in?");
        const int code = b.net.wait<chat::chat_res>().error_code_();
        stray += b.net.take_queued().size();
        if (code != nserror::NOT_IN_ROOM)
        {
            ++still_in;
            b.net.send(chat::leave_room_req());
            b.net.wait<chat::leave_room_res>();
        }
        // lets the server settle: tries sent back to back hit the race much less often
        // 서버가 가라앉게 둔다. 쉬지 않고 이어 보내면 경합에 훨씬 덜 걸린다
        pause_for(SETTLE);
    }
    EXPECT_EQ(still_in, 0);
    while (b.net.try_next(lobby_test::QUIET))
    {
        ++stray;
    }
    EXPECT_EQ(stray, std::size_t{0});

    // a's notices: b in and out in turn, ending outside
    // a의 알림: b의 입장과 퇴장이 번갈아 오고 퇴장으로 끝난다
    std::size_t notices = 0;
    bool in_turn = true;
    while (const auto m = a.net.try_next(lobby_test::QUIET))
    {
        if (!m->is<chat::room_member_noti>())
        {
            // a line of b, which is outside the room as far as b knows
            // b가 알기로는 방 밖에 있는 b의 줄
            in_turn = false;
            continue;
        }
        const auto n = m->as<chat::room_member_noti>();
        in_turn = in_turn && n.player_id() == b.id && n.joined() == (notices % 2 == 0);
        ++notices;
    }
    EXPECT(in_turn);
    EXPECT_EQ(notices % 2, std::size_t{0});
    EXPECT_EQ(rooms(b), std::string("30:1"));
    EXPECT_EQ(chat_code(a, "alone"), static_cast<int>(nserror::SUCCESS));
    line(a, a, "alone");
    b.net.expect_quiet();
}

// The same with room_list_req: the list asked before the DISCONNECT may arrive before its answer, never after.
// No pause between tries: the race is hit often enough without one.
//
// room_list_req로 같은 것: DISCONNECT 전에 물은 목록은 그 답보다 먼저 올 수는 있어도 뒤에 오면 안 된다. 시도 사이에
// 쉬지 않는다. 쉬지 않아도 경합에 충분히 자주 걸린다.
void reopen_during_room_list(const lobby_endpoint& e)
{
    constexpr int TRIES = 3000;
    user a(e.port, "a");
    std::size_t stray = 0;
    for (int i = 0; i < TRIES; ++i)
    {
        expect_at_most_answer<chat::room_list_res>(a.net.send_then_reopen(chat::room_list_req()));
        send_chat(a, "x");
        EXPECT_EQ(a.net.wait<chat::chat_res>().error_code_(), static_cast<int>(nserror::NOT_IN_ROOM));
        stray += a.net.take_queued().size();
    }
    while (a.net.try_next(lobby_test::QUIET))
    {
        ++stray;
    }
    EXPECT_EQ(stray, std::size_t{0});
}

// ---- message-level errors ----
// ---- 메시지 수준의 오류 ----

std::vector<char> with_msgid(std::uint32_t msgid, std::initializer_list<char> body = {})
{
    std::vector<char> out(wirecore::lpn::MSGID_SIZE + body.size());
    wirecore::lpn::put_u32(out.data(), msgid);
    std::copy(body.begin(), body.end(), out.data() + wirecore::lpn::MSGID_SIZE);
    return out;
}

void message_errors(const lobby_endpoint& e)
{
    user a(e.port, "a");
    EXPECT_EQ(join(a, 20), 1);

    // Unknown msgid, and missing required field -> ignored. The next reply is the one to the next request.
    // 모르는 msgid와 빠진 required 필드 -> 무시한다. 다음 답은 다음 요청의 것이다.
    a.net.send_payload(with_msgid(wirecore::lpn::fnv1a32("chat.no_such_message")));
    chat::chat_noti server_only;
    server_only.set_player_id(1);
    server_only.set_name("x");
    server_only.set_text("x");
    a.net.send(server_only);
    a.net.send_payload(with_msgid(wirecore::lpn::msgid_of<chat::login_req>()));
    a.net.send_payload(with_msgid(wirecore::lpn::msgid_of<chat::chat_req>()));
    a.net.send_payload(with_msgid(wirecore::lpn::msgid_of<chat::join_room_req>()));
    EXPECT_EQ(chat_code(a, "still here"), static_cast<int>(nserror::SUCCESS));
    line(a, a, "still here");

    // Payload shorter than a msgid, and protobuf parse failure -> the connection is closed, and the room is left
    // msgid보다 짧은 페이로드와 protobuf 파싱 실패 -> 연결을 닫고, 방에서 나간다
    const std::vector<std::vector<char>> broken = {
        {0},
        {0, 0, 0},
        // a string field that says 5 bytes and has 1
        // 5바이트라고 하고 1바이트만 담은 string 필드
        with_msgid(wirecore::lpn::msgid_of<chat::login_req>(), {0x0A, 0x05, 'a'}),
    };
    for (const std::vector<char>& payload : broken)
    {
        user bad(e.port, "bad");
        EXPECT_EQ(join(bad, 20), 2);
        member(a, bad, true);
        bad.net.send_payload(payload);
        EXPECT(bad.net.wait_closed());
        member(a, bad, false);
    }
}

struct scenario
{
    const char* name;
    void (*run)(const lobby_endpoint&);
};

} // namespace

int run_lobby_scenarios(const lobby_endpoint& e)
{
    // login_rows is first: it expects the first player_id of the server
    // login_rows가 첫 번째다. 서버의 첫 player_id를 기대한다
    const scenario all[] = {
        {"login_rows", &login_rows},
        {"room_rows", &room_rows},
        {"room_id_limits", &room_id_limits},
        {"pipelined_requests", &pipelined_requests},
        {"ordering", &ordering},
        {"reopen", &reopen},
        {"reopen_during_join", &reopen_during_join},
        {"reopen_during_room_list", &reopen_during_room_list},
        {"message_errors", &message_errors},
    };
    failures = 0;
    for (const scenario& s : all)
    {
        const int before = failures;
        std::cout << "[ run  ] " << s.name << "\n";
        s.run(e);
        wait_no_rooms(e.port);
        std::cout << (failures == before ? "[  ok  ] " : "[ FAIL ] ") << s.name << "\n";
    }
    return failures;
}
