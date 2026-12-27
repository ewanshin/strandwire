#pragma once

// The LOBBY contract of docs/protocol.md section 8, checked from a client on an open LOBBY tunnel. The same
// scenarios run against the single server (single_host.cpp) and against gateway + ChatServer (gateway_host.cpp).
// Where the gateway differs at the tunnel level, nothing is checked.
//
// This header includes neither server: ServerLib and wirecore's logging both define server_log, so no translation
// unit may see both.
//
// docs/protocol.md 8절의 LOBBY 계약을 열린 LOBBY 터널의 클라이언트에서 확인한다. 같은 시나리오를 단일
// 서버(single_host.cpp)와 gateway + ChatServer(gateway_host.cpp)에 돌린다. gateway가 터널 수준에서 다른 곳은
// 확인하지 않는다.
//
// 이 헤더는 어느 서버도 include하지 않는다. ServerLib과 wirecore의 logging이 둘 다 server_log를 정의하므로, 어떤
// 번역 단위도 둘을 함께 보면 안 된다.

#include <chrono>
#include <cstddef>
#include <cstdint>

// What each host must configure its server with.
// 각 host가 서버에 설정해야 하는 값.
constexpr std::size_t SCENARIO_MAX_MEMBERS = 3; // room size limit / 방 인원 한도
constexpr unsigned SCENARIO_SHARDS = 4;         // server shards / 서버 샤드 수

struct lobby_endpoint
{
    std::uint16_t port = 0; // client port on 127.0.0.1 / 127.0.0.1의 클라이언트 포트
    // how long a login survives a closed LOBBY tunnel
    // 닫힌 LOBBY 터널 뒤에 로그인이 남는 시간
    std::chrono::milliseconds linger{0};
};

// Runs every scenario against a freshly started server and returns the number of failed checks. A client that
// cannot go on (nothing arrives, or the wrong message) ends the process with exit code 1.
//
// 막 시작한 서버에 모든 시나리오를 돌리고 실패한 확인의 수를 돌려준다. 클라이언트가 더 갈 수 없으면(아무것도
// 오지 않거나 다른 메시지가 오면) 종료 코드 1로 프로세스를 끝낸다.
int run_lobby_scenarios(const lobby_endpoint& e);
