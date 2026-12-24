#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include <asio.hpp>

#include "ServerLib/session.h"
#include "ServerLib/session_manager.h"
#include "common/lpn/sid.h"
#include "common/lpn/wire.h"
#include "common/server_define.h"

struct server_options
{
    // address to listen on; 0.0.0.0 = every interface
    // listen할 주소. 0.0.0.0 = 모든 인터페이스
    std::string ip = "0.0.0.0";
    // 0 picks an ephemeral port (see server::port())
    // 0은 임시 포트를 고른다 (server::port() 참고)
    std::uint16_t port = LISTEN_PORT;
    unsigned threads = 1; // clamped to at least 1 / 최소 1로 보정한다
    // listen queue length. init_instance() throws when it is above the OS limit (see os_limits.h).
    // listen 큐 길이. OS 한도보다 크면 init_instance()가 throw한다 (os_limits.h 참고).
    int backlog = 1024;
    // Most sessions at once; a connection above it is closed right after accept. init_instance()
    // throws when the open-files limit (`ulimit -n`) cannot hold this many plus a small reserve.
    //
    // 동시 세션 최대 수. 이를 넘는 연결은 accept 직후 닫는다. 열린 파일 수 한도(`ulimit -n`)가 이만큼에
    // 약간의 여유를 더한 수를 담지 못하면 init_instance()가 throw한다.
    unsigned max_sessions = 1000;
    // This server's own sid. Its type decides which tunnel it serves; anycast CONNECTs for that
    // type are accepted with this value. Default: LOBBY instance 1.
    //
    // 이 서버 자신의 sid. type이 어느 터널을 서비스할지 정한다. 그 type의 anycast CONNECT는
    // 이 값으로 받아들인다. 기본값: LOBBY 인스턴스 1.
    lpn::sid sid{0, 0, static_cast<std::uint16_t>(lpn::tunnel::lobby), 1};
    std::chrono::milliseconds session_timeout = lpn::SESSION_TIMEOUT;
    // most members in one chat room; a join above it gets ROOM_FULL
    // 채팅방 하나의 최대 인원. 넘는 입장은 ROOM_FULL을 받는다
    unsigned max_room_members = 300;
};

// Owns the shards (one io_context per worker thread), the acceptor, the worker threads and the
// message handlers.
//
// 샤드들(워커 스레드마다 io_context 하나), acceptor, 워커 스레드, 메시지 핸들러를 소유한다.
class server
{
public:
    explicit server(server_options options);
    ~server();

    server(const server&) = delete;
    server& operator=(const server&) = delete;

    // Opens, binds and listens. From here the OS completes TCP handshakes into the backlog, but
    // nothing is accepted or read until start(). Throws on a port in use or no permission.
    //
    // open, bind, listen을 한다. 이제부터 OS가 TCP 핸드셰이크를 끝내 backlog에 넣지만, start()까지
    // 아무것도 accept하거나 읽지 않는다. 사용 중인 포트나 권한 없음이면 throw한다.
    void init_instance();
    // Spawns the signal handler, the accept loop and the worker threads; packets are handled from
    // here. Requires init_instance(). Returns immediately.
    //
    // 시그널 핸들러, accept 루프, 워커 스레드를 띄운다. 이제부터 패킷을 처리한다.
    // init_instance()가 먼저 필요하다. 바로 돌아온다.
    void start();
    // Requests shutdown: closes the acceptor and every session. Non-blocking, idempotent.
    // 종료를 요청한다. acceptor와 모든 세션을 닫는다. 논블로킹이고 멱등이다.
    void stop();
    // Joins the worker threads. Returns after stop() has drained all work.
    // 워커 스레드를 join한다. stop()이 모든 작업을 비운 뒤에 돌아온다.
    void wait();
    // Releases the listen socket. Call after wait() (or without start()); idempotent.
    // listen 소켓을 놓는다. wait() 뒤에 (또는 start() 없이) 호출한다. 멱등이다.
    void exit_instance();

    std::uint16_t port() const;
    std::size_t session_count() const
    {
        return manager_.count();
    }
    session_manager& manager()
    {
        return manager_;
    }
    const server_options& options() const
    {
        return options_;
    }

private:
    using work_guard = asio::executor_work_guard<asio::io_context::executor_type>;

    asio::awaitable<void> accept_loop();

    server_options options_;
    // Declared before everything that runs on its io_contexts, so it is destroyed after them.
    // Shard 0 also runs accept_loop() and the shutdown handler: one thread, so they never touch the
    // acceptor or the retry timer at the same time.
    //
    // 그 io_context 위에서 도는 모든 것보다 먼저 선언한다. 그래서 그것들보다 나중에 파괴된다.
    // 샤드 0은 accept_loop()와 종료 핸들러도 돌린다. 스레드가 하나라서 acceptor와 재시도 타이머를
    // 동시에 만지는 일이 없다.
    session_manager manager_;
    asio::steady_timer accept_retry_;
    asio::ip::tcp::acceptor acceptor_;
    asio::signal_set signals_;
    server_context ctx_;
    // Keep each shard's io_context running while it has no session. Created by start(); released by
    // the shutdown handler on shard 0.
    //
    // 세션이 없는 동안에도 각 샤드의 io_context가 돌게 한다. start()가 만들고 샤드 0의 종료 핸들러가 놓는다.
    std::vector<work_guard> guards_;
    std::vector<std::thread> threads_;
    std::atomic<bool> stopping_{false};
    // connections closed for exceeding max_sessions; touched only on shard 0
    // max_sessions를 넘어 닫은 연결 수. 샤드 0에서만 만진다
    std::uint64_t rejected_ = 0;
    // round-robin position for the next accepted session; touched only on shard 0
    // 다음에 accept할 세션의 라운드 로빈 위치. 샤드 0에서만 만진다
    std::size_t next_shard_ = 0;
};
