// Tests of ChatLib in process: a real wirecore gateway and backend_app with chat_service (tests/chat_host.h), and raw
// LPN clients over TCP (tests/lobby_client.h). They check the handlers and replies of docs/protocol.md section 8,
// rooms across shards, the ordering rules, close on a bad payload, and detach and reattach (session linger).
// `chat_test --verbose` prints the server log at debug level; without it the log is off.
//
// ChatLib을 한 프로세스에서 시험한다: 실제 wirecore gateway와 chat_service를 둔 backend_app(tests/chat_host.h), 그리고
// TCP 위의 LPN 클라이언트(tests/lobby_client.h). docs/protocol.md 8절의 핸들러와 답, 샤드에 걸친 방, 순서 규칙, 잘못된
// 페이로드에 닫기, detach와 다시 붙기(세션 linger)를 확인한다.
// `chat_test --verbose`는 서버 로그를 debug 수준으로 찍는다. 없으면 로그는 꺼진다.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "ChatLib/chat_options.h"
#include "chat.pb.h"
#include "error_code.pb.h"
#include "tests/chat_host.h"
#include "tests/lobby_client.h"
#include "wirecore/app/server_config.h"
#include "wirecore/lpn/msgid.h"
#include "wirecore/testing/test_support.h"

#define CHECK(cond) LOBBY_CHECK(cond)

using namespace lobby_test;

namespace
{

bool verbose_log = false;

// Shared by every client the main thread uses (tests/lobby_client.h).
// 메인 스레드가 쓰는 모든 클라이언트가 함께 쓴다(tests/lobby_client.h).
asio::io_context client_io;

chat_host_options host_options()
{
    chat_host_options o;
    o.threads = 4;
    o.linger = 300ms;
    o.verbose = verbose_log;
    return o;
}

// ---- requests ----

std::int32_t login(lobby_client& c, const std::string& name)
{
    chat::login_req req;
    req.set_name(name);
    c.send(req);
    const auto res = c.wait<chat::login_res>();
    CHECK(res.error_code_() == nserror::SUCCESS);
    CHECK(res.player_id() > 0);
    return res.player_id();
}

chat::join_room_res join(lobby_client& c, std::int32_t room_id)
{
    chat::join_room_req req;
    req.set_room_id(room_id);
    c.send(req);
    return c.wait<chat::join_room_res>();
}

void join_ok(lobby_client& c, std::int32_t room_id, std::int32_t members)
{
    const auto res = join(c, room_id);
    CHECK(res.error_code_() == nserror::SUCCESS);
    CHECK(res.room_id() == room_id);
    CHECK(res.member_count() == members);
}

std::int32_t leave(lobby_client& c)
{
    c.send(chat::leave_room_req());
    return c.wait<chat::leave_room_res>().error_code_();
}

std::int32_t say(lobby_client& c, const std::string& text)
{
    chat::chat_req req;
    req.set_text(text);
    c.send(req);
    return c.wait<chat::chat_res>().error_code_();
}

chat::room_list_res room_list(lobby_client& c)
{
    c.send(chat::room_list_req());
    return c.wait<chat::room_list_res>();
}

std::int32_t login_error(lobby_client& c, const std::string& name)
{
    chat::login_req req;
    req.set_name(name);
    c.send(req);
    return c.wait<chat::login_res>().error_code_();
}

// ---- expectations ----

void expect_member(lobby_client& c, std::int32_t player_id, const std::string& name, bool joined)
{
    const auto n = c.expect<chat::room_member_noti>();
    CHECK(n.player_id() == player_id);
    CHECK(n.name() == name);
    CHECK(n.joined() == joined);
}

void expect_line(lobby_client& c, std::int32_t player_id, const std::string& name, const std::string& text)
{
    const auto n = c.expect<chat::chat_noti>();
    CHECK(n.player_id() == player_id);
    CHECK(n.name() == name);
    CHECK(n.text() == text);
}

bool is_room_message(const message& m)
{
    return m.is<chat::chat_noti>() || m.is<chat::room_member_noti>();
}

// A room message as text, to compare sequences: "j<id>", "l<id>" or "c<id>:<text>".
// 순서를 비교하려고 방 메시지를 글로 적는다: "j<id>", "l<id>", "c<id>:<text>".
std::string describe(const message& m)
{
    if (m.is<chat::room_member_noti>())
    {
        const auto n = m.as<chat::room_member_noti>();
        return (n.joined() ? "j" : "l") + std::to_string(n.player_id());
    }
    const auto n = m.as<chat::chat_noti>();
    return "c" + std::to_string(n.player_id()) + ":" + n.text();
}

// The index of the shard the next session opened lands on, given the counts before it opened.
// 열리기 전의 수를 주면, 다음에 열린 세션이 들어간 샤드의 번호.
std::size_t new_session_shard(wirecore::backend_server& backend, const std::vector<std::size_t>& before)
{
    for (std::size_t i = 0; i < backend.shard_count(); ++i)
    {
        if (backend.shard(i).session_count() == before[i] + 1)
        {
            return i;
        }
    }
    fail(__FILE__, __LINE__, "no shard gained a session");
}

// True once shard `i` holds `n` sessions, within ARRIVE.
// ARRIVE 안에 샤드 `i`의 세션 수가 `n`이 되면 true.
bool wait_session_count(wirecore::backend_server& backend, std::size_t i, std::size_t n)
{
    const auto end = std::chrono::steady_clock::now() + ARRIVE;
    while (backend.shard(i).session_count() != n)
    {
        if (std::chrono::steady_clock::now() >= end)
        {
            return false;
        }
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

std::vector<std::size_t> session_counts(wirecore::backend_server& backend)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < backend.shard_count(); ++i)
    {
        out.push_back(backend.shard(i).session_count());
    }
    return out;
}

// ---- tests ----

// Three clients in room 1: the sender gets chat_res, then its own chat_noti; the others get the line with the
// sender's name. Each join is announced to the members already there, not to the joiner.
//
// 방 1의 클라이언트 셋: 보낸 쪽은 chat_res, 그다음 자기 chat_noti를 받는다. 다른 쪽은 보낸 쪽 이름이 든 줄을 받는다.
// 입장은 이미 있는 멤버에게 알리고, 들어온 쪽에는 알리지 않는다.
void test_login_chat_one_room()
{
    chat_host host(host_options());
    lobby_client a(client_io, host.port());
    lobby_client b(client_io, host.port());
    lobby_client c(client_io, host.port());
    a.open();
    b.open();
    c.open();
    const std::int32_t ida = login(a, "alice");
    const std::int32_t idb = login(b, "bob");
    const std::int32_t idc = login(c, "carol");
    CHECK(ida < idb && idb < idc);

    join_ok(a, 1, 1);
    join_ok(b, 1, 2);
    expect_member(a, idb, "bob", true);
    join_ok(c, 1, 3);
    expect_member(a, idc, "carol", true);
    expect_member(b, idc, "carol", true);

    chat::chat_req req;
    req.set_text("hello");
    a.send(req);
    CHECK(a.expect<chat::chat_res>().error_code_() == nserror::SUCCESS);
    expect_line(a, ida, "alice", "hello");
    expect_line(b, ida, "alice", "hello");
    expect_line(c, ida, "alice", "hello");
    a.expect_quiet();
    b.expect_quiet();
    c.expect_quiet();
}

// Every row of the reply table in docs/protocol.md section 8 that the other tests do not reach.
// docs/protocol.md 8절 답 표에서 다른 테스트가 닿지 않는 모든 행.
void test_replies()
{
    chat_host host(host_options());
    lobby_client a(client_io, host.port());
    lobby_client b(client_io, host.port());
    a.open();
    b.open();

    // before login / 로그인 전
    CHECK(say(a, "x") == nserror::NOT_LOGGED_IN);
    CHECK(join(a, 1).error_code_() == nserror::NOT_LOGGED_IN);
    CHECK(leave(a) == nserror::NOT_LOGGED_IN);
    CHECK(room_list(a).error_code_() == nserror::NOT_LOGGED_IN);

    // names / 이름
    CHECK(login_error(a, "") == nserror::INVALID_NAME);
    CHECK(login_error(a, std::string(65, 'n')) == nserror::INVALID_NAME);
    CHECK(login_error(a, "\xC3\x28") == nserror::INVALID_NAME);
    const std::int32_t ida = login(a, std::string(64, 'n'));
    CHECK(login_error(a, "again") == nserror::ALREADY_LOGGED_IN);
    const std::int32_t idb = login(b, "bob");

    // outside a room / 방 밖에서
    CHECK(say(a, "x") == nserror::NOT_IN_ROOM);
    CHECK(leave(a) == nserror::NOT_IN_ROOM);

    join_ok(a, 2, 1);
    CHECK(join(a, 2).error_code_() == nserror::ALREADY_IN_ROOM);
    CHECK(join(a, 3).error_code_() == nserror::ALREADY_IN_ROOM);
    join_ok(b, 2, 2);
    expect_member(a, idb, "bob", true);

    // not UTF-8: nothing goes to the room / UTF-8이 아니다. 방에는 아무것도 가지 않는다
    CHECK(say(a, "\xFF") == nserror::INVALID_TEXT);
    a.expect_quiet();
    b.expect_quiet();

    // leave: the others hear it, the leaver gets no more of the room
    // 퇴장: 다른 쪽이 듣고, 나간 쪽은 방의 것을 더 받지 않는다
    CHECK(leave(a) == nserror::SUCCESS);
    expect_member(b, ida, std::string(64, 'n'), false);
    CHECK(say(b, "after") == nserror::SUCCESS);
    expect_line(b, idb, "bob", "after");
    a.expect_quiet();
    CHECK(say(a, "x") == nserror::NOT_IN_ROOM);
    // leave, then join another room / 나간 뒤 다른 방에 들어간다
    join_ok(a, 3, 1);
    a.expect_quiet();
    b.expect_quiet();
}

// 40 clients spread over 4 shards join room 7 one by one, then several of them chat. Each one sees exactly the joins
// and lines that came after its own join_room_res, in the same order as every other member.
//
// 샤드 4개에 퍼진 클라이언트 40개가 하나씩 방 7에 들어가고, 그중 몇이 채팅한다. 각자는 자기 join_room_res 뒤에 온 입장과
// 줄을 정확히, 다른 모든 멤버와 같은 순서로 본다.
void test_rooms_across_shards()
{
    constexpr std::size_t CLIENTS = 40;
    chat_host host(host_options());
    std::vector<std::unique_ptr<lobby_client>> clients;
    std::vector<std::int32_t> ids;
    for (std::size_t i = 0; i < CLIENTS; ++i)
    {
        clients.push_back(std::make_unique<lobby_client>(client_io, host.port()));
        clients.back()->open();
        ids.push_back(login(*clients.back(), "p" + std::to_string(i)));
    }
    // the clients really are on every shard / 클라이언트는 정말로 모든 샤드에 있다
    for (std::size_t s = 0; s < host.backend().shard_count(); ++s)
    {
        CHECK(host.backend().shard(s).session_count() > 0);
    }

    // every room message, in the order the owner made them
    // 맡은 샤드가 만든 순서대로의 모든 방 메시지
    std::vector<std::string> events;
    std::vector<std::size_t> joined_at(CLIENTS);
    for (std::size_t i = 0; i < CLIENTS; ++i)
    {
        join_ok(*clients[i], 7, static_cast<std::int32_t>(i + 1));
        joined_at[i] = events.size();
        events.push_back("j" + std::to_string(ids[i]));
    }
    // Each line is sent after the previous chat_res, so the owner sees the lines in this order.
    // 줄마다 앞선 chat_res 뒤에 보낸다. 그래서 맡은 샤드는 이 순서로 줄을 본다.
    for (std::size_t i = 0; i < CLIENTS; i += 7)
    {
        const std::string text = "line " + std::to_string(i);
        CHECK(say(*clients[i], text) == nserror::SUCCESS);
        events.push_back("c" + std::to_string(ids[i]) + ":" + text);
    }
    for (std::size_t i = 0; i < CLIENTS; ++i)
    {
        // its own join is not announced to it / 자기 입장은 자기에게 알리지 않는다
        const std::vector<std::string> expected(events.begin() + static_cast<std::ptrdiff_t>(joined_at[i] + 1),
                                                events.end());
        std::vector<std::string> seen;
        while (seen.size() < expected.size())
        {
            const message m = clients[i]->next();
            CHECK(is_room_message(m));
            seen.push_back(describe(m));
        }
        CHECK(seen == expected);
        clients[i]->expect_quiet(10ms);
    }
}

// One client chats about every millisecond while others join and leave its room many times: nothing of the room
// arrives before join_room_res or after leave_room_res.
//
// 클라이언트 하나가 약 1 ms마다 채팅하는 동안 다른 클라이언트들이 그 방에 여러 번 들어가고 나간다. 방의 어떤 것도
// join_room_res 전이나 leave_room_res 뒤에 오지 않는다.
void test_ordering_join_leave()
{
    constexpr std::int32_t ROOM = 2;
    chat_host host(host_options());
    // the talker is used by the chatter thread while the main thread reads the watchers, so it has its own
    // main 스레드가 watcher를 읽는 동안 talker는 chatter 스레드가 쓰므로 자기 것을 갖는다
    asio::io_context talker_io;
    lobby_client talker(talker_io, host.port());
    talker.open();
    login(talker, "talker");
    join_ok(talker, ROOM, 1);

    std::vector<std::unique_ptr<lobby_client>> watchers;
    for (int i = 0; i < 6; ++i)
    {
        watchers.push_back(std::make_unique<lobby_client>(client_io, host.port()));
        watchers.back()->open();
        login(*watchers.back(), "w" + std::to_string(i));
    }

    std::atomic<bool> stop{false};
    std::thread chatter(
        [&]
        {
            // Closed loop: each line waits for its chat_res, and what came before it is read and dropped, so nothing
            // piles up toward the gateway's send queue limit.
            //
            // 닫힌 고리: 줄마다 자기 chat_res를 기다리고, 그 앞에 온 것은 읽어서 버린다. 그래서 gateway의 송신 큐
            // 한도 쪽으로 쌓이는 것이 없다.
            chat::chat_req req;
            int n = 0;
            while (!stop.load())
            {
                req.set_text("t" + std::to_string(n++));
                talker.send(req);
                while (!talker.next().is<chat::chat_res>())
                {
                }
                std::this_thread::sleep_for(1ms);
            }
        });

    for (int round = 0; round < 5; ++round)
    {
        for (auto& w : watchers)
        {
            chat::join_room_req req;
            req.set_room_id(ROOM);
            w->send(req);
            // the first message after leave_room_res must be join_room_res
            // leave_room_res 뒤의 첫 메시지는 join_room_res여야 한다
            const auto res = w->expect<chat::join_room_res>();
            CHECK(res.error_code_() == nserror::SUCCESS);
            // a few lines of the room / 방의 줄 몇 개
            for (int k = 0; k < 3; ++k)
            {
                CHECK(is_room_message(w->next()));
            }
            w->send(chat::leave_room_req());
            for (;;)
            {
                const message m = w->next();
                if (m.is<chat::leave_room_res>())
                {
                    CHECK(m.as<chat::leave_room_res>().error_code_() == nserror::SUCCESS);
                    break;
                }
                CHECK(is_room_message(m));
            }
        }
    }
    // the talker still chats: still nothing for the watchers / talker는 아직 채팅한다. watcher에게는 여전히 아무것도 없다
    for (auto& w : watchers)
    {
        w->expect_quiet();
    }
    stop.store(true);
    chatter.join();
}

void test_room_full()
{
    chat_host_options o = host_options();
    o.chat.max_members = 3;
    chat_host host(o);
    std::vector<std::unique_ptr<lobby_client>> clients;
    for (int i = 0; i < 4; ++i)
    {
        clients.push_back(std::make_unique<lobby_client>(client_io, host.port()));
        clients.back()->open();
        login(*clients.back(), "f" + std::to_string(i));
    }
    join_ok(*clients[0], 1, 1);
    join_ok(*clients[1], 1, 2);
    join_ok(*clients[2], 1, 3);
    const auto full = join(*clients[3], 1);
    CHECK(full.error_code_() == nserror::ROOM_FULL);
    CHECK(!full.has_room_id());
    CHECK(!full.has_member_count());
    // a refused join announces nothing and leaves the client outside / 거절된 입장은 아무것도 알리지 않고 밖에 둔다
    CHECK(say(*clients[3], "x") == nserror::NOT_IN_ROOM);
    const auto list = room_list(*clients[3]);
    CHECK(list.max_members() == 3);
    CHECK(list.rooms_size() == 1 && list.rooms(0).member_count() == 3);
    // a place frees up / 자리가 생긴다
    CHECK(leave(*clients[0]) == nserror::SUCCESS);
    join_ok(*clients[3], 1, 3);
}

void test_room_list()
{
    chat_host host(host_options());
    std::vector<std::unique_ptr<lobby_client>> clients;
    for (int i = 0; i < 5; ++i)
    {
        clients.push_back(std::make_unique<lobby_client>(client_io, host.port()));
        clients.back()->open();
        login(*clients.back(), "r" + std::to_string(i));
    }
    // rooms 1 and 5 are owned by shard 1, room 2 by shard 2 / 방 1과 5는 샤드 1이, 방 2는 샤드 2가 맡는다
    join_ok(*clients[0], 5, 1);
    join_ok(*clients[1], 1, 1);
    join_ok(*clients[2], 1, 2);
    join_ok(*clients[3], 2, 1);
    // in a room or not / 방에 있든 없든
    for (lobby_client* asker : {clients[4].get(), clients[1].get()})
    {
        const auto list = room_list(*asker);
        CHECK(list.error_code_() == nserror::SUCCESS);
        CHECK(list.max_members() == 300);
        CHECK(list.rooms_size() == 3);
        CHECK(list.rooms(0).room_id() == 1 && list.rooms(0).member_count() == 2);
        CHECK(list.rooms(1).room_id() == 2 && list.rooms(1).member_count() == 1);
        CHECK(list.rooms(2).room_id() == 5 && list.rooms(2).member_count() == 1);
    }
    // the last member out removes the room / 마지막 멤버가 나가면 방이 없어진다
    CHECK(leave(*clients[3]) == nserror::SUCCESS);
    const auto list = room_list(*clients[4]);
    CHECK(list.rooms_size() == 2);
    CHECK(list.rooms(0).room_id() == 1 && list.rooms(1).room_id() == 5);
}

void test_room_id_edges()
{
    chat_host host(host_options());
    lobby_client c(client_io, host.port());
    c.open();
    login(c, "edge");
    CHECK(join(c, 0).error_code_() == nserror::INVALID_ROOM);
    CHECK(join(c, -1).error_code_() == nserror::INVALID_ROOM);
    CHECK(join(c, INT_MIN).error_code_() == nserror::INVALID_ROOM);
    join_ok(c, INT_MAX, 1);
    CHECK(say(c, "top") == nserror::SUCCESS);
    CHECK(c.expect<chat::chat_noti>().text() == "top");
    const auto list = room_list(c);
    CHECK(list.rooms_size() == 1 && list.rooms(0).room_id() == INT_MAX);
}

// A payload shorter than a msgid, and one that does not parse, close the connection. An unknown msgid and a missing
// required field are dropped, and the connection stays.
//
// msgid보다 짧은 페이로드와 파싱되지 않는 페이로드는 연결을 닫는다. 모르는 msgid와 빠진 required 필드는 버리고,
// 연결은 남는다.
void test_bad_payload_closes()
{
    chat_host host(host_options());

    lobby_client shorter(client_io, host.port());
    shorter.open();
    const std::vector<char> two = {'\x87', '\x29'};
    shorter.send_payload(two);
    CHECK(shorter.wait_closed());

    lobby_client broken(client_io, host.port());
    broken.open();
    login(broken, "broken");
    std::vector<char> bad = wirecore::lpn::encode_message(chat::chat_req());
    bad.push_back('\xFF'); // field 31, wire type 7: no such wire type / 필드 31, wire type 7: 없는 wire type
    broken.send_payload(bad);
    CHECK(broken.wait_closed());

    lobby_client kept(client_io, host.port());
    kept.open();
    // a msgid the server does not handle (one of its own replies) / 서버가 다루지 않는 msgid(서버 자신의 답 하나)
    chat::login_res unknown;
    unknown.set_error_code_(0);
    kept.send(unknown);
    // login_req without its required name / required인 name이 없는 login_req
    kept.send(chat::login_req());
    kept.expect_quiet();
    login(kept, "kept");
}

// DISCONNECT of the LOBBY tunnel leaves the room at once (the others hear it) but keeps the login. A CONNECT within
// the linger time finds the client logged in and in no room.
//
// LOBBY 터널의 DISCONNECT는 곧바로 방에서 나가지만(다른 쪽이 듣는다) 로그인은 남긴다. linger 시간 안의 CONNECT는
// 클라이언트를 로그인한 채 어느 방에도 없는 상태로 찾는다.
void test_reopen_keeps_login()
{
    // long, so a stalled runner still reopens within it
    // 길게 둔다. 그래서 러너가 멈칫해도 그 안에 다시 연다
    chat_host_options o = host_options();
    o.linger = 2s;
    chat_host host(o);
    const std::vector<std::size_t> before = session_counts(host.backend());
    lobby_client a(client_io, host.port());
    lobby_client b(client_io, host.port());
    a.open();
    const std::size_t shard = new_session_shard(host.backend(), before);
    b.open();
    const std::int32_t ida = login(a, "alice");
    login(b, "bob");
    join_ok(a, 1, 1);
    join_ok(b, 1, 2);
    a.expect<chat::room_member_noti>();

    a.disconnect();
    expect_member(b, ida, "alice", false);
    std::this_thread::sleep_for(50ms);
    a.open();
    CHECK(say(a, "x") == nserror::NOT_IN_ROOM);
    CHECK(login_error(a, "alice2") == nserror::ALREADY_LOGGED_IN);
    // still the same player / 여전히 같은 플레이어다
    join_ok(a, 1, 2);
    expect_member(b, ida, "alice", true);
    // and it stays past the linger time / 그리고 linger 시간이 지나도 남는다
    std::this_thread::sleep_for(o.linger + 300ms);
    CHECK(say(a, "still") == nserror::SUCCESS);
    expect_line(a, ida, "alice", "still");
    expect_line(b, ida, "alice", "still");
    a.expect_quiet();
    b.expect_quiet();

    // not reopened within the linger time: the login is gone
    // linger 시간 안에 다시 열지 않으면 로그인이 없어진다
    const std::size_t left = host.backend().shard(shard).session_count() - 1;
    a.disconnect();
    expect_member(b, ida, "alice", false);
    CHECK(wait_session_count(host.backend(), shard, left));
    a.open();
    CHECK(say(a, "x") == nserror::NOT_LOGGED_IN);
}

void test_reopen_after_linger_is_logged_out()
{
    chat_host host(host_options());
    const std::vector<std::size_t> before = session_counts(host.backend());
    lobby_client a(client_io, host.port());
    a.open();
    const std::size_t shard = new_session_shard(host.backend(), before);
    const std::int32_t first = login(a, "alice");
    a.disconnect();
    // the detached session ends with its linger time / detach된 세션은 linger 시간과 함께 끝난다
    CHECK(wait_session_count(host.backend(), shard, before[shard]));
    a.open();
    CHECK(say(a, "x") == nserror::NOT_LOGGED_IN);
    CHECK(login(a, "alice") > first);
}

// A client on a shard other than the room's owner sends join_room_req and closes its connection at once. In half the
// rounds a DISCONNECT goes in the same write, so the session always detaches while its join is still on its way; in
// the others the join may finish first. Either way the member that was already there sees the ghost join and then
// exactly one leave, nobody sees the ghost after its leave, and the room ends with the right count.
//
// 방을 맡은 샤드가 아닌 샤드의 클라이언트가 join_room_req를 보내고 곧바로 연결을 닫는다. 절반의 차례에서는 같은 쓰기에
// DISCONNECT가 들어간다. 그래서 세션은 언제나 입장이 아직 가는 중에 detach된다. 나머지 차례에서는 입장이 먼저 끝날 수
// 있다. 어느 쪽이든 이미 있던 멤버는 유령의 입장과 정확히 한 번의 퇴장을 보고, 퇴장 뒤에는 아무도 유령을 보지 않으며,
// 방은 맞는 인원으로 끝난다.
void test_close_during_cross_shard_join()
{
    // Longer than ARRIVE: the ghost's leave can only come from the detach, never from the end of its linger.
    // ARRIVE보다 길다. 유령의 퇴장은 detach에서만 올 수 있고, linger가 끝나서 오지는 않는다.
    chat_host_options o = host_options();
    o.linger = 60s;
    chat_host host(o);
    lobby_client p(client_io, host.port());
    lobby_client q(client_io, host.port());
    p.open();
    q.open();
    const std::int32_t idp = login(p, "p");
    const std::int32_t idq = login(q, "q");

    // Clients that land on shard 3 stay open and idle, and the ghosts stay detached for the whole test, so the session
    // counts only grow while a ghost is picked.
    //
    // 샤드 3에 떨어진 클라이언트는 열린 채 가만히 두고, 유령은 테스트 내내 detach된 채 남는다. 그래서 유령을 고르는
    // 동안 세션 수는 늘기만 한다.
    std::vector<std::unique_ptr<lobby_client>> idle;
    // rooms 3, 7, 11, ... are owned by shard 3 / 방 3, 7, 11, ...은 샤드 3이 맡는다
    CHECK(host.backend().shard_count() == 4);
    for (std::int32_t room = 3; room < 3 + 4 * 6; room += 4)
    {
        std::unique_ptr<lobby_client> ghost;
        while (!ghost)
        {
            const std::vector<std::size_t> before = session_counts(host.backend());
            auto c = std::make_unique<lobby_client>(client_io, host.port());
            c->open();
            if (new_session_shard(host.backend(), before) != 3)
            {
                ghost = std::move(c);
            }
            else
            {
                idle.push_back(std::move(c));
            }
        }
        const std::int32_t idg = login(*ghost, "ghost");
        join_ok(p, room, 1);

        chat::join_room_req req;
        req.set_room_id(room);
        if (room % 8 == 3)
        {
            // the backend sees the DISCONNECT in the same batch, before the owner can answer the join
            // 뒷단은 같은 묶음에서 DISCONNECT를 본다. 맡은 샤드가 입장에 답하기 전이다
            ghost->send_then_disconnect(req);
        }
        else
        {
            ghost->send(req);
        }
        ghost->close();

        // the member that was there: the ghost's join, then exactly one leave
        // 이미 있던 멤버: 유령의 입장, 그다음 정확히 한 번의 퇴장
        expect_member(p, idg, "ghost", true);
        expect_member(p, idg, "ghost", false);

        const auto res = join(q, room);
        CHECK(res.error_code_() == nserror::SUCCESS);
        CHECK(res.member_count() == 2);
        expect_member(p, idq, "q", true);
        CHECK(say(p, "from p") == nserror::SUCCESS);
        CHECK(say(q, "from q") == nserror::SUCCESS);
        expect_line(p, idp, "p", "from p");
        expect_line(p, idq, "q", "from q");
        expect_line(q, idp, "p", "from p");
        expect_line(q, idq, "q", "from q");
        const auto list = room_list(p);
        CHECK(list.rooms_size() == 1 && list.rooms(0).room_id() == room && list.rooms(0).member_count() == 2);

        p.expect_quiet();
        q.expect_quiet();
        CHECK(leave(p) == nserror::SUCCESS);
        expect_member(q, idp, "p", false);
        CHECK(leave(q) == nserror::SUCCESS);
        p.expect_quiet(10ms);
        q.expect_quiet(10ms);
    }
}

// The end of a ghost's linger time sends nothing more: its leave went out at the detach.
// 유령의 linger 시간이 끝나도 더 보내는 것은 없다. 퇴장은 detach 때 나갔다.
void test_linger_end_after_abandoned_join()
{
    constexpr std::int32_t ROOM = 3; // owned by shard 3 / 샤드 3이 맡는다
    chat_host host(host_options());
    lobby_client p(client_io, host.port());
    p.open();
    login(p, "p");
    join_ok(p, ROOM, 1);
    std::vector<std::unique_ptr<lobby_client>> idle;
    std::unique_ptr<lobby_client> ghost;
    std::size_t shard = 0;
    std::vector<std::size_t> before;
    while (!ghost)
    {
        before = session_counts(host.backend());
        auto c = std::make_unique<lobby_client>(client_io, host.port());
        c->open();
        shard = new_session_shard(host.backend(), before);
        if (shard != 3)
        {
            ghost = std::move(c);
        }
        else
        {
            idle.push_back(std::move(c));
        }
    }
    const std::int32_t idg = login(*ghost, "ghost");
    chat::join_room_req req;
    req.set_room_id(ROOM);
    ghost->send_then_disconnect(req);
    ghost->close();
    expect_member(p, idg, "ghost", true);
    expect_member(p, idg, "ghost", false);
    CHECK(wait_session_count(host.backend(), shard, before[shard]));
    p.expect_quiet();
}

// ---- config ----

// A config file in the temp folder, removed at the end of the scope.
// 임시 폴더의 설정 파일. scope가 끝나면 지운다.
struct temp_config
{
    explicit temp_config(const std::string& json)
        : path(std::filesystem::temp_directory_path() /
               ("chat_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json"))
    {
        std::ofstream(path, std::ios::binary) << json;
    }

    ~temp_config()
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    std::string utf8() const
    {
        const std::u8string s = path.u8string();
        return {s.begin(), s.end()};
    }

    std::filesystem::path path;
};

wirecore::backend_file load(const std::string& json, chat_options& out)
{
    const temp_config file(json);
    return load_chat_file(file.utf8(), out);
}

void test_load_chat_file()
{
    chat_options o;
    o.max_members = 7;
    wirecore::backend_file f = load(R"({"bind_port": 9000})", o);
    CHECK(f.problems.empty());
    CHECK(f.bind_port == 9000);
    CHECK(f.linger_ms == 30000);
    CHECK(o.max_members == 300);

    f = load(R"({"log": {"level": "warn"}, "link": {"sndhwm": 5}, "bind_port": 9001, "session_timeout_ms": 700,
                 "threads": 3, "room": {"max_members": 3}, "linger_ms": 500})",
             o);
    CHECK(f.problems.empty());
    CHECK(f.log.level() == "warn");
    CHECK(f.link.sndhwm() == 5);
    CHECK(f.bind_port == 9001);
    CHECK(f.session_timeout_ms == 700);
    CHECK(f.threads == 3);
    CHECK(f.linger_ms == 500);
    CHECK(o.max_members == 3);

    // 0 is off / 0은 끈 것이다
    f = load(R"({"linger_ms": 0})", o);
    CHECK(f.linger_ms == 0);

    f = load(R"({"room": {"max_members": 0}})", o);
    CHECK(f.problems.size() == 1 && f.problems[0] == "room.max_members: must be 1 or more");
    CHECK(o.max_members == 300);
    f = load(R"({"room": {"max_members": 65536}})", o);
    CHECK(f.problems.size() == 1 && f.problems[0].find("room.max_members") == 0);
    f = load(R"({"room": {"max_members": 65535}})", o);
    CHECK(f.problems.empty() && o.max_members == 65535);

    bool threw = false;
    try
    {
        load(R"({"no_such_key": 1})", o);
    }
    catch (const wirecore::config_error&)
    {
        threw = true;
    }
    CHECK(threw);
}

// Prints the name first, so a failed CHECK names its test.
// 이름을 먼저 찍는다. 그래서 실패한 CHECK가 자기 테스트를 알린다.
void run(const char* name, void (*test)())
{
    std::cout << name << "\n";
    test();
}

} // namespace

int main(int argc, char* argv[])
{
    wirecore::testing::init();
    verbose_log = argc > 1 && std::strcmp(argv[1], "--verbose") == 0;

    run("test_load_chat_file", &test_load_chat_file);
    run("test_login_chat_one_room", &test_login_chat_one_room);
    run("test_replies", &test_replies);
    run("test_rooms_across_shards", &test_rooms_across_shards);
    run("test_ordering_join_leave", &test_ordering_join_leave);
    run("test_room_full", &test_room_full);
    run("test_room_list", &test_room_list);
    run("test_room_id_edges", &test_room_id_edges);
    run("test_bad_payload_closes", &test_bad_payload_closes);
    run("test_reopen_keeps_login", &test_reopen_keeps_login);
    run("test_reopen_after_linger_is_logged_out", &test_reopen_after_linger_is_logged_out);
    run("test_close_during_cross_shard_join", &test_close_during_cross_shard_join);
    run("test_linger_end_after_abandoned_join", &test_linger_end_after_abandoned_join);

    std::cout << "chat_test OK\n";
    return 0;
}
