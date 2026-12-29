#pragma once

// DummyClient's command line and the DATA payload of echo mode. Apart from main.cpp so dummy_client_test can
// check both without a server.
//
// DummyClient의 명령줄과 echo 모드의 DATA 페이로드. 서버 없이 dummy_client_test가 둘을 확인할 수 있도록
// main.cpp에서 떼어 둔다.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "wirecore/common/server_define.h"

// chat: log in and chat in rooms. echo: send stamped DATA and measure the round trip. idle: open the tunnel and
// only heartbeat.
//
// chat: 로그인하고 방에서 채팅한다. echo: 시각을 담은 DATA를 보내고 왕복 시간을 잰다. idle: 터널만 열고
// 하트비트만 보낸다.
enum class client_mode
{
    chat,
    echo,
    idle,
};

struct client_options
{
    client_mode mode = client_mode::chat;
    std::string ip = "127.0.0.1";
    std::uint16_t port = wirecore::LISTEN_PORT;
    // local address to bind before connect; empty = the OS chooses
    // 연결 전에 bind할 원본 주소. 비어 있으면 OS가 고른다
    std::string bind_ip;
    int sessions = 100;
    int duration_sec = 0;
    int interval_ms = 1000;
    int first_index = 1001;
    int rooms = 10;
    int chats_per_room = 10;
    // chat only: sessions per fixed room; 0 = random rooms. Above 0, rooms and chats_per_room are ignored.
    // chat 전용: 고정 방 하나의 세션 수. 0이면 임의의 방이다. 0보다 크면 rooms와 chats_per_room은 무시한다.
    int room_size = 0;
    // echo only: DATA in flight per session; 0 = open loop, one every interval_ms
    // echo 전용: 세션마다 응답을 기다리는 DATA 수. 0이면 open-loop로 interval_ms마다 하나
    int window = 1;
    // echo only / echo 전용
    int payload_bytes = 32;
    // seconds between two progress lines in the log; 0 = none
    // 로그의 진행 줄 사이의 초. 0이면 없다
    int report_sec = 5;
    // empty = the logger's default / 비어 있으면 로거 기본값
    std::string log_level;
    std::string log_dir;
};

// Options are all "--name value"; unknown names are ignored. nullopt with `error` set on a bad value.
// 옵션은 모두 "--name value" 형식이며 모르는 이름은 무시한다. 값이 잘못되면 `error`를 채우고 nullopt를 반환한다.
std::optional<client_options> parse_client_options(int argc, char* argv[], std::string& error);

// The fixed room of the session with this index when room_size > 0: the first room_size indexes from first_index are
// room 1, the next room_size are room 2, and so on.
//
// room_size > 0일 때 이 index 세션의 고정 방이다. first_index부터 room_size개의 index는 방 1, 다음 room_size개는
// 방 2이고, 이후도 같다.
int room_of(int index, int first_index, int room_size);

// What echo mode writes at the start of each payload.
// echo 모드가 페이로드 앞에 쓰는 것.
struct echo_stamp
{
    std::uint32_t index = 0; // sender session / 보낸 세션
    std::uint64_t ns = 0;    // steady_clock send time / steady_clock 송신 시각
};

// [u32 sender index][u64 send time ns][zero padding], big-endian
// [u32 보낸 세션 index][u64 송신 시각 ns][0 채움], big-endian
inline constexpr std::size_t ECHO_STAMP_SIZE = 12;

// `bytes` is the whole payload size; anything below ECHO_STAMP_SIZE is raised to it.
// `bytes`는 페이로드 전체 크기다. ECHO_STAMP_SIZE보다 작으면 그 크기로 올린다.
std::vector<char> make_echo_payload(std::uint32_t index, std::uint64_t ns, std::size_t bytes);

// nullopt when the payload is too short to hold a stamp
// 페이로드가 stamp를 담기에 짧으면 nullopt
std::optional<echo_stamp> read_echo_payload(std::span<const char> payload);
