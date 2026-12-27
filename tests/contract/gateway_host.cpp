// Runs the LOBBY contract scenarios against gateway + ChatServer's backend, both in this process (chat_host.h).
// LOBBY 계약 시나리오를 gateway + ChatServer의 뒷단에 돌린다. 둘 다 이 프로세스 안에 있다(chat_host.h).

#include <chrono>
#include <iostream>

#include "tests/chat_host.h"
#include "tests/contract/lobby_scenarios.h"

int main()
{
    wirecore::testing::init();

    lobby_test::chat_host_options opt;
    opt.threads = SCENARIO_SHARDS;
    opt.chat.max_members = SCENARIO_MAX_MEMBERS;
    // far above the time the scenarios leave a tunnel closed, so a slow machine passes too
    // 시나리오가 터널을 닫아 두는 시간보다 훨씬 길게 둔다. 그래서 느린 장비에서도 통과한다
    opt.linger = std::chrono::seconds(30);
    int failures = 0;
    {
        lobby_test::chat_host host(opt);
        failures = run_lobby_scenarios({host.port(), opt.linger});
    }
    if (failures != 0)
    {
        std::cerr << "contract_gateway_test: " << failures << " checks failed\n";
        return 1;
    }
    std::cout << "contract_gateway_test: OK\n";
    return 0;
}
