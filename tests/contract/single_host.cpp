// Runs the LOBBY contract scenarios against the single server (ServerLib). No wirecore logging header may be
// included here: it defines the same server_log macro as ServerLib.
//
// LOBBY 계약 시나리오를 단일 서버(ServerLib)에 돌린다. 여기에는 wirecore의 logging 헤더를 include하면 안 된다.
// ServerLib과 같은 server_log 매크로를 정의한다.

#include <chrono>
#include <iostream>

#include "ServerLib/server.h"
#include "tests/contract/lobby_scenarios.h"
// header-only, no logging: the dialog-free process setup and the test limits
// header-only이고 logging이 없다: 대화 상자 없는 프로세스 설정과 테스트 한도
#include "wirecore/testing/test_support.h"

int main()
{
    wirecore::testing::init();

    server_options opt;
    opt.ip = "127.0.0.1";
    opt.port = 0;
    opt.backlog = wirecore::testing::TEST_BACKLOG;
    opt.max_sessions = wirecore::testing::TEST_MAX_SESSIONS;
    opt.threads = SCENARIO_SHARDS;
    opt.max_room_members = static_cast<unsigned>(SCENARIO_MAX_MEMBERS);
    // no client heartbeats in the scenarios
    // 시나리오의 클라이언트는 하트비트를 보내지 않는다
    opt.session_timeout = std::chrono::seconds(60);
    server srv(opt);
    srv.init_instance();
    srv.start();

    // the single server keeps a login as long as the connection, so any reopen is within the linger time
    // 단일 서버는 연결이 있는 동안 로그인을 유지한다. 그래서 언제 다시 열어도 linger 시간 안이다
    const int failures = run_lobby_scenarios({srv.port(), std::chrono::hours(24)});

    srv.stop();
    srv.wait();
    if (failures != 0)
    {
        std::cerr << "contract_single_test: " << failures << " checks failed\n";
        return 1;
    }
    std::cout << "contract_single_test: OK\n";
    return 0;
}
