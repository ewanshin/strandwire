// The byte examples and the msgid table of docs/protocol.md, produced by wirecore's encoder from ProtoLib/chat.proto.
// The expected strings are the contract with every client: if one of them has to change, every client in every language
// has to change with it. The wire below the messages is checked by wirecore's own wire_test.
//
// docs/protocol.md의 바이트 예시와 msgid 표를 ProtoLib/chat.proto와 wirecore의 인코더로 만들어 본다. 기대 문자열은 모든
// 클라이언트와의 계약이다. 하나라도 바꿔야 한다면 모든 언어의 모든 클라이언트가 함께 바뀌어야 한다. 메시지 아래의
// 와이어는 wirecore의 wire_test가 확인한다.

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <utility>
#include <vector>

#include "chat.pb.h"
#include "wirecore/lpn/frame.h"
#include "wirecore/lpn/msgid.h"
#include "wirecore/lpn/sid.h"
#include "wirecore/lpn/wire.h"
#include "wirecore/testing/test_support.h"

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::cerr << __FILE__ << ":" << __LINE__ << " CHECK failed: " #cond "\n";                                  \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    }                                                                                                                  \
    while (0)

namespace lpn = wirecore::lpn;

namespace
{

// "00 1F 4D" -> bytes. Spaces and '|' are ignored so the strings can be pasted from docs/protocol.md.
// "00 1F 4D" -> 바이트. 공백과 '|'는 무시하므로 docs/protocol.md의 문자열을 그대로 붙여 넣을 수 있다.
std::vector<char> from_hex(std::string_view text)
{
    std::vector<char> out;
    int high = -1;
    for (const char c : text)
    {
        int v = -1;
        if (c >= '0' && c <= '9')
            v = c - '0';
        else if (c >= 'A' && c <= 'F')
            v = c - 'A' + 10;
        else if (c >= 'a' && c <= 'f')
            v = c - 'a' + 10;
        if (v < 0)
            continue;
        if (high < 0)
        {
            high = v;
        }
        else
        {
            out.push_back(static_cast<char>(high * 16 + v));
            high = -1;
        }
    }
    return out;
}

// If this fails, either the messages changed or the document is wrong: fix both together.
// 실패하면 메시지가 바뀌었거나 문서가 틀린 것이다. 둘을 함께 고친다.
void test_documented_examples()
{
    const std::uint64_t anycast = lpn::sid{0, 0, 11, 0}.value();
    const std::uint64_t server = lpn::sid{0, 0, 11, 1}.value();
    const auto data = [&](const google::protobuf::Message& m)
    {
        return lpn::encode(
            lpn::make_tunnel(lpn::tunnel::lobby, lpn::packet_type::data, server, lpn::encode_message(m)));
    };

    CHECK(lpn::encode(lpn::make_tunnel(lpn::tunnel::lobby, lpn::packet_type::connect, anycast)) ==
          from_hex("00 00 00 0A | 01 | 0B | 00 00 00 00 00 0B 00 00"));
    CHECK(lpn::encode(lpn::make_tunnel(lpn::tunnel::lobby, lpn::packet_type::connect, server)) ==
          from_hex("00 00 00 0A | 01 | 0B | 00 00 00 00 00 0B 00 01"));

    chat::login_req login_req;
    login_req.set_name("alice");
    CHECK(data(login_req) == from_hex("00 00 00 15 | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                      "87 29 27 DF | 0A 05 61 6C 69 63 65"));

    chat::login_res login_res;
    login_res.set_error_code_(0);
    login_res.set_player_id(1);
    CHECK(data(login_res) == from_hex("00 00 00 12 | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                      "89 29 2B 05 | 08 00 10 01"));

    chat::chat_req chat_req;
    chat_req.set_text("hi");
    CHECK(data(chat_req) == from_hex("00 00 00 12 | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                     "42 A3 E0 C2 | 0A 02 68 69"));

    chat::chat_res chat_res;
    chat_res.set_error_code_(0);
    CHECK(data(chat_res) == from_hex("00 00 00 10 | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                     "40 A3 DD 9C | 08 00"));

    chat::chat_noti chat_noti;
    chat_noti.set_player_id(1);
    chat_noti.set_name("alice");
    chat_noti.set_text("hi");
    CHECK(data(chat_noti) == from_hex("00 00 00 1B | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                      "99 8A 08 8A | 08 01 12 05 61 6C 69 63 65 1A 02 68 69"));

    chat::join_room_req join_room_req;
    join_room_req.set_room_id(7);
    CHECK(data(join_room_req) == from_hex("00 00 00 10 | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                          "37 F8 13 AC | 08 07"));

    chat::join_room_res join_room_res;
    join_room_res.set_error_code_(0);
    join_room_res.set_room_id(7);
    join_room_res.set_member_count(12);
    CHECK(data(join_room_res) == from_hex("00 00 00 14 | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                          "39 F8 16 D2 | 08 00 10 07 18 0C"));

    CHECK(data(chat::leave_room_req()) == from_hex("00 00 00 0E | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                                   "A9 02 E3 C3"));

    chat::room_member_noti room_member_noti;
    room_member_noti.set_player_id(1);
    room_member_noti.set_name("alice");
    room_member_noti.set_joined(true);
    CHECK(data(room_member_noti) == from_hex("00 00 00 19 | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                             "69 D8 3F 24 | 08 01 12 05 61 6C 69 63 65 18 01"));

    CHECK(data(chat::room_list_req()) == from_hex("00 00 00 0E | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                                  "AC F7 34 E2"));

    chat::room_list_res room_list_res;
    room_list_res.set_error_code_(0);
    for (const auto& [room_id, members] : {std::pair{7, 2}, std::pair{8, 1}})
    {
        chat::room_info* info = room_list_res.add_rooms();
        info->set_room_id(room_id);
        info->set_member_count(members);
    }
    room_list_res.set_max_members(300);
    CHECK(data(room_list_res) == from_hex("00 00 00 1F | 03 | 0B | 00 00 00 00 00 0B 00 01 | "
                                          "AA F7 31 BC | 08 00 12 04 08 07 10 02 12 04 08 08 10 01 18 AC 02"));

    // msgid table in section 8
    // 8절의 msgid 표
    CHECK(lpn::msgid_of<chat::login_req>() == 2267621343u);
    CHECK(lpn::msgid_of<chat::login_res>() == 2301176581u);
    CHECK(lpn::msgid_of<chat::chat_req>() == 1118036162u);
    CHECK(lpn::msgid_of<chat::chat_res>() == 1084480924u);
    CHECK(lpn::msgid_of<chat::chat_noti>() == 2575960202u);
    CHECK(lpn::msgid_of<chat::join_room_req>() == 939004844u);
    CHECK(lpn::msgid_of<chat::join_room_res>() == 972560082u);
    CHECK(lpn::msgid_of<chat::leave_room_req>() == 2835538883u);
    CHECK(lpn::msgid_of<chat::leave_room_res>() == 2869094121u);
    CHECK(lpn::msgid_of<chat::room_member_noti>() == 1775779620u);
    CHECK(lpn::msgid_of<chat::room_list_req>() == 2901882082u);
    CHECK(lpn::msgid_of<chat::room_list_res>() == 2868326844u);
}

} // namespace

int main()
{
    wirecore::testing::init();
    test_documented_examples();
    std::cout << "wire_test: OK\n";
    return 0;
}
