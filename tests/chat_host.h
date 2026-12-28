#pragma once

// Gateway + ChatServer's backend in one process, for tests: a wirecore gateway_server on 127.0.0.1 (ephemeral port)
// and a backend_app with one chat_service per shard, set up as ChatServer's main does it (load, init_instance,
// chat_shared::attach, start). Clients connect to port() with lobby_client (tests/lobby_client.h).
//
//   chat_host_options o;  o.threads = 4;  o.linger = 300ms;  o.chat.max_members = 3;
//   chat_host host(o);    lobby_client c(io, host.port());   host.backend().shard(i).session_count();
//
// The backend's logger runs from the constructor to the destructor, so only one host at a time.
//
// 테스트용으로 한 프로세스에 둔 gateway + ChatServer의 뒷단: 127.0.0.1(임시 포트)의 wirecore gateway_server와, 샤드마다
// chat_service 하나를 둔 backend_app. ChatServer의 main이 하는 그대로 준비한다(읽기, init_instance,
// chat_shared::attach, start). 클라이언트는 lobby_client(tests/lobby_client.h)로 port()에 연결한다.
//
//   chat_host_options o;  o.threads = 4;  o.linger = 300ms;  o.chat.max_members = 3;
//   chat_host host(o);    lobby_client c(io, host.port());   host.backend().shard(i).session_count();
//
// 뒷단의 로거가 생성자부터 소멸자까지 돌므로 한 번에 host 하나만 둔다.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <asio.hpp>

#include "ChatLib/chat_options.h"
#include "ChatLib/chat_service.h"
#include "ChatLib/chat_shared.h"
#include "tests/lobby_client.h"
#include "wirecore/backend/backend_app.h"
#include "wirecore/backend/backend_server.h"
#include "wirecore/gateway/gateway_server.h"
#include "wirecore/lpn/sid.h"
#include "wirecore/testing/test_support.h"

namespace lobby_test
{

struct chat_host_options
{
    std::size_t threads = 4; // backend shards / 뒷단 샤드 수
    std::chrono::milliseconds linger{300};
    unsigned gateway_threads = 2;                                 // gateway shards / gateway 샤드 수
    unsigned max_sessions = wirecore::testing::TEST_MAX_SESSIONS; // the gateway's / gateway의 값
    chat_options chat;
    // backend and gateway log at debug level on the console; off otherwise
    // 뒷단과 gateway가 콘솔에 debug 수준으로 로그한다. 아니면 끈다
    bool verbose = false;
};

class chat_host
{
public:
    static constexpr const char* BACKEND_SID = "0.0.11.1";
    static constexpr const char* GATEWAY_SID = "0.0.2.1";

    explicit chat_host(const chat_host_options& o)
        : shared_(o.chat)
    {
        // bind_port has no ephemeral 0, so take a free port first.
        // bind_port에는 임시 포트 0이 없으므로 먼저 빈 포트를 얻는다.
        std::uint16_t link_port = 0;
        {
            asio::io_context io;
            const asio::ip::tcp::acceptor probe(io, {asio::ip::make_address("127.0.0.1"), 0});
            link_port = probe.local_endpoint().port();
        }
        wirecore::backend_file file;
        file.bind_port = link_port;
        file.threads = static_cast<std::uint32_t>(o.threads);
        file.linger_ms = static_cast<std::uint32_t>(o.linger.count());
        // no client heartbeats, so no KEEPALIVE: the backend's session timeout must outlast every test
        // 클라이언트 하트비트가 없으므로 KEEPALIVE도 없다. 뒷단의 세션 timeout은 어느 테스트보다도 길어야 한다
        file.session_timeout_ms = 60000;
        file.link.set_ping_interval_ms(static_cast<std::int32_t>(PING.count()));
        file.link.set_dead_after_ms(static_cast<std::int32_t>(DEAD.count()));
        file.log.set_level(o.verbose ? "debug" : "off");
        file.log.set_console(o.verbose);
        backend_ = std::make_unique<wirecore::backend_app>(
            "chat_test",
            [file](const std::string&)
            {
                return file;
            },
            [this](std::size_t shard_index, const wirecore::backend_config&)
            {
                return std::make_unique<chat_service>(shared_, shard_index);
            });
        std::vector<std::string> args = {"chat_test", "--ip", "127.0.0.1", "--sid", BACKEND_SID, "--config", "unused"};
        std::vector<char*> argv;
        for (std::string& a : args)
        {
            argv.push_back(a.data());
        }
        LOBBY_CHECK(backend_->pre_init_instance(static_cast<int>(argv.size()), argv.data()));
        LOBBY_CHECK(backend_->init_instance());
        shared_.attach(*backend_->server());
        LOBBY_CHECK(backend_->start());

        wirecore::gateway_options g;
        g.ip = "127.0.0.1";
        g.port = 0;
        g.threads = o.gateway_threads;
        g.backlog = wirecore::testing::TEST_BACKLOG;
        g.max_sessions = o.max_sessions;
        g.sid = wirecore::lpn::sid::parse(GATEWAY_SID).value();
        // no client heartbeats in these tests
        // 이 테스트들에는 클라이언트 하트비트가 없다
        g.session_timeout = std::chrono::milliseconds(60000);
        g.link.peers.push_back(
            {wirecore::lpn::sid::parse(BACKEND_SID).value(), "tcp://127.0.0.1:" + std::to_string(link_port)});
        g.link.ping_interval = PING;
        g.link.dead_after = DEAD;
        gateway_ = std::make_unique<wirecore::gateway_server>(g);
        gateway_->init_instance();
        gateway_->start();
        const auto end = std::chrono::steady_clock::now() + ARRIVE;
        while (gateway_->backends_up() != 1)
        {
            LOBBY_CHECK(std::chrono::steady_clock::now() < end);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    ~chat_host()
    {
        gateway_->stop();
        gateway_->exit_instance();
        backend_->stop();
        backend_->exit_instance();
    }

    chat_host(const chat_host&) = delete;
    chat_host& operator=(const chat_host&) = delete;

    // the gateway's client port
    // gateway의 클라이언트 포트
    std::uint16_t port() const
    {
        return gateway_->port();
    }

    // Any thread: session_count(), backends_up().
    // 어느 스레드에서든: session_count(), backends_up().
    wirecore::gateway_server& gateway()
    {
        return *gateway_;
    }

    // Any thread: shard_count(), shard(i).session_count().
    // 어느 스레드에서든: shard_count(), shard(i).session_count().
    wirecore::backend_server& backend()
    {
        return *backend_->server();
    }

private:
    // roomy, so a loaded CI runner does not declare the link dead
    // 여유 있게 둔다. 그래서 부하가 걸린 CI 러너가 link를 죽었다고 보지 않는다
    static constexpr std::chrono::milliseconds PING{400};
    static constexpr std::chrono::milliseconds DEAD{2000};

    // declared first: the services keep a reference to it until the backend_app is gone
    // 먼저 선언한다. 서비스가 backend_app이 사라질 때까지 이것의 참조를 쥔다
    chat_shared shared_;
    std::unique_ptr<wirecore::backend_app> backend_;
    std::unique_ptr<wirecore::gateway_server> gateway_;
};

} // namespace lobby_test
