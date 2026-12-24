#include "ServerLib/server.h"

#include <algorithm>
#include <stdexcept>

#include "ServerLib/lobby_service.h"
#include "ServerLib/server_log.h"
#include "common/error_text.h"
#include "common/os_limits.h"

namespace
{

// pause after a failed accept
// accept가 실패한 뒤 쉬는 시간
constexpr std::chrono::milliseconds ACCEPT_RETRY_DELAY{100};

// descriptors besides the sessions: listen socket, log files, stdio, a few spare
// 세션 말고 필요한 디스크립터: listen 소켓, 로그 파일, 표준 입출력, 약간의 여유
constexpr long long FD_RESERVE = 64;

} // namespace

// Construction registers the message handlers but opens nothing: the socket is bound in
// init_instance(). A msgid collision between two handlers throws here, before any port is taken.
//
// 생성은 메시지 핸들러를 등록할 뿐 아무것도 열지 않는다. 소켓은 init_instance()에서 바인딩한다.
// 두 핸들러의 msgid 충돌은 포트를 잡기 전인 여기서 throw한다.
server::server(server_options options)
    : options_(options),
      manager_(std::max(1u, options.threads)),
      accept_retry_(manager_.shard_at(0).io()),
      acceptor_(manager_.shard_at(0).io()),
      signals_(manager_.shard_at(0).io(), SIGINT, SIGTERM),
      ctx_{options.sid, options.session_timeout, std::max(1u, options.max_room_members), {}}
{
    options_.threads = std::max(1u, options_.threads);
    // throws std::logic_error on a msgid collision
    // msgid 충돌이면 std::logic_error를 던진다
    register_lobby_handlers(ctx_.lobby);
}

// Destroying a running server stops it first so the worker threads never outlive the io_contexts
// they run on. All three calls are no-ops if they already happened.
//
// 실행 중인 서버를 파괴하면 먼저 멈춘다. 그래서 워커 스레드가 자신이 도는 io_context보다 오래
// 살지 않는다. 세 호출 모두 이미 일어났다면 아무 일도 하지 않는다.
server::~server()
{
    stop();
    wait();
    exit_instance();
}

// Open, bind, listen. The kernel now completes handshakes and queues the connections (and any
// bytes they send) in the backlog; the process holds the port but touches no connection until
// start(). Throws (port in use, no permission) before any thread exists.
//
// open, bind, listen. 이제 커널이 핸드셰이크를 끝내고 연결(과 그 연결이 보낸 바이트)을 backlog에
// 쌓는다. 프로세스는 포트를 쥐고 있지만 start()까지 어떤 연결도 건드리지 않는다.
// 스레드가 생기기 전에 throw한다 (사용 중인 포트, 권한 없음).
void server::init_instance()
{
    // Refuse to start when the OS would cut the queue below what was asked for: a burst of connects
    // sized for the asked length would then be reset. The operator lowers listen_config.backlog or
    // raises the OS limit. Where the limit is unknown (Windows) nothing is checked.
    //
    // OS가 큐를 요청한 길이보다 짧게 자르면 시작을 거부한다. 요청한 길이에 맞춘 연결 폭주가 그러면
    // reset된다. 운영자는 listen_config.backlog를 낮추거나 OS 한도를 올린다. 한도를 모르는
    // 환경(Windows)에서는 검사하지 않는다.
    if (const auto limit = os_limits::listen_backlog_limit(); limit && options_.backlog > *limit)
        throw std::runtime_error("listen_config.backlog " + std::to_string(options_.backlog) +
                                 " exceeds the OS limit " + std::to_string(*limit) + " (" +
                                 os_limits::listen_backlog_limit_name() + "): lower the backlog or raise the OS limit");
    // Same rule for the open-files limit: each session holds a socket, and the listen socket, the log
    // files and stdio need a few more. Running out later shows up as failing accepts under load.
    //
    // 열린 파일 수 한도에도 같은 규칙이다. 세션마다 소켓 하나를 쥐고, listen 소켓과 로그 파일, 표준 입출력이
    // 몇 개 더 필요하다. 나중에 모자라면 부하 때 accept 실패로 나타난다.
    if (const auto files = os_limits::open_files_limit();
        files && static_cast<long long>(options_.max_sessions) + FD_RESERVE > *files)
        throw std::runtime_error("listen_config.max_sessions " + std::to_string(options_.max_sessions) + " needs " +
                                 std::to_string(options_.max_sessions + FD_RESERVE) + " open files but the limit is " +
                                 std::to_string(*files) + " (ulimit -n): lower max_sessions or raise the limit");
    const asio::ip::tcp::endpoint ep(asio::ip::make_address(options_.ip), options_.port);
    acceptor_.open(ep.protocol());
    // Lets the server restart right away while old connections are still in TIME_WAIT.
    // 옛 연결이 아직 TIME_WAIT에 있어도 서버를 바로 재시작할 수 있게 한다.
    acceptor_.set_option(asio::socket_base::reuse_address(true));
    acceptor_.bind(ep);
    // The queue length comes from the options. asio's own default is SOMAXCONN, only 128 on macOS,
    // and a burst of connects that overflows the queue gets reset.
    //
    // 큐 길이는 옵션에서 온다. asio의 기본값은 SOMAXCONN이고 macOS에서는 128뿐이라, 연결이 한꺼번에
    // 몰려 큐가 넘치면 reset된다.
    acceptor_.listen(options_.backlog);
    server_log.info("listening on ", options_.ip, ":", port(), ", not accepting yet");
}

// Launch everything that runs on the shards: the signal handler, the accept loop and the worker
// threads. Returns as soon as the workers are running; the caller waits with wait().
//
// 샤드에서 도는 모든 것을 띄운다. 시그널 핸들러, accept 루프, 워커 스레드.
// 워커가 돌기 시작하면 바로 돌아온다. 호출자는 wait()로 기다린다.
void server::start()
{
    if (!acceptor_.is_open())
        throw std::logic_error("server::start() before init_instance()");

    // Ctrl+C / SIGTERM: asio delivers the signal as a completion on shard 0's io_context, so stop()
    // runs on a worker thread like any other handler. ec is set when stop() cancels the wait.
    //
    // Ctrl+C / SIGTERM: asio는 시그널을 샤드 0의 io_context의 완료로 전달하므로 stop()은 다른 핸들러처럼
    // 워커 스레드에서 실행된다. stop()이 대기를 취소하면 ec가 설정된다.
    signals_.async_wait(
        [this](const std::error_code& ec, int)
        {
            if (!ec)
                stop();
        });

    asio::co_spawn(manager_.shard_at(0).executor(), accept_loop(), asio::detached);

    // One worker thread per shard, each running only its shard's io_context. A session's handlers
    // never run concurrently because its shard has one thread; no strand is needed.
    //
    // 샤드마다 워커 스레드 하나, 각자 자기 샤드의 io_context만 돌린다. 샤드에 스레드가 하나뿐이므로
    // 세션의 핸들러는 동시에 실행되지 않는다. strand가 필요 없다.
    for (std::size_t i = 0; i < manager_.shard_count(); ++i)
        guards_.emplace_back(manager_.shard_at(i).executor());
    for (std::size_t i = 0; i < manager_.shard_count(); ++i)
        threads_.emplace_back(
            [&io = manager_.shard_at(i).io()]
            {
                io.run();
            });

    server_log.info("server start: ip=", options_.ip, " port=", port(), " threads=", options_.threads,
                    " sid=", options_.sid.to_string(), " timeout=", options_.session_timeout.count(), "ms");
}

// Closes the listen socket directly, so it must run when no worker thread is alive: after wait(),
// or when start() never happened. The acceptor was already closed by stop() on a started server.
//
// listen 소켓을 직접 닫으므로 살아 있는 워커 스레드가 없을 때 실행해야 한다. wait() 뒤, 또는
// start()가 일어나지 않았을 때. 시작된 서버에서는 stop()이 이미 acceptor를 닫았다.
void server::exit_instance()
{
    std::error_code ec;
    acceptor_.close(ec);
}

// Request shutdown from any thread. Non-blocking: the work is posted to shard 0, so it cannot run
// in the middle of accept_loop(). close_all() reaches each shard after any session add() already
// posted there, so no accepted session is missed. Once the acceptor and every session are closed,
// the retry timer is cancelled and the work guards are released, nothing is pending,
// io_context::run() returns in every worker, and wait() completes. Idempotent through the atomic flag.
//
// 어느 스레드에서든 종료를 요청한다. 논블로킹이다. 작업을 샤드 0에 post하므로 accept_loop() 중간에
// 끼어들 수 없다. close_all()은 이미 그 샤드에 post된 세션 add() 뒤에 닿으므로 accept된 세션을 빠뜨리지
// 않는다. acceptor와 모든 세션이 닫히고, 재시도 타이머가 취소되고, work guard를 놓으면 대기 중인 것이
// 없어 모든 워커에서 io_context::run()이 돌아오고 wait()가 끝난다. atomic 플래그로 멱등이다.
void server::stop()
{
    if (stopping_.exchange(true))
        return;
    asio::post(manager_.shard_at(0).executor(),
               [this]
               {
                   std::error_code ec;
                   signals_.cancel(ec);
                   acceptor_.close(ec);
                   accept_retry_.cancel();
                   manager_.close_all();
                   guards_.clear();
               });
}

// Joins the workers. Returns only after stop() drained all work; on a running server without a
// stop() request it blocks until a signal stops it.
//
// 워커를 join한다. stop()이 모든 작업을 비운 뒤에만 돌아온다. stop() 요청 없이 실행 중인 서버에서는
// 시그널이 멈출 때까지 블로킹한다.
void server::wait()
{
    for (auto& t : threads_)
        if (t.joinable())
            t.join();
    threads_.clear();
}

// The port actually bound. Differs from options_.port only when that was 0 (ephemeral, tests).
// 실제로 바인딩된 포트. options_.port가 0일 때(임시 포트, 테스트)만 그 값과 다르다.
std::uint16_t server::port() const
{
    std::error_code ec;
    const auto ep = acceptor_.local_endpoint(ec);
    return ec ? 0 : ep.port();
}

// One accept at a time until the acceptor is closed. Runs on shard 0. Each accepted socket is
// created on the next shard in turn (round robin), which becomes that session's home for its whole life.
//
// acceptor가 닫힐 때까지 한 번에 accept 하나. 샤드 0에서 돈다. accept된 소켓마다 차례대로 다음
// 샤드(라운드 로빈) 위에 만들어지고, 그 샤드가 세션의 평생 집이 된다.
asio::awaitable<void> server::accept_loop()
{
    for (;;)
    {
        shard& target = manager_.shard_at(next_shard_);
        std::error_code ec;
        session::socket_type socket =
            co_await acceptor_.async_accept(target.executor(), asio::redirect_error(asio::use_awaitable, ec));
        // stop() closed the acceptor: the loop ends here. A socket accepted just before that is dropped,
        // because close_all() has already run.
        //
        // stop()이 acceptor를 닫았다. 루프는 여기서 끝난다. 그 직전에 accept된 소켓은 버린다.
        // close_all()이 이미 실행됐기 때문이다.
        if (!acceptor_.is_open())
            co_return;
        if (ec)
        {
            // A failure such as running out of descriptors stays until something is freed, so an
            // immediate retry would spin and flood the log. Wait, then accept again.
            //
            // 디스크립터 소진 같은 실패는 무언가 풀릴 때까지 계속된다. 바로 재시도하면 쉬지 않고 돌며
            // 로그를 쏟아낸다. 기다린 뒤 다시 accept한다.
            server_log.error("accept failed: ", netsys::describe(ec));
            accept_retry_.expires_after(ACCEPT_RETRY_DELAY);
            co_await accept_retry_.async_wait(asio::redirect_error(asio::use_awaitable, ec));
            if (!acceptor_.is_open())
                co_return;
            continue;
        }
        // Full: close the socket at once (the client sees a reset). Log the first one and then every
        // 1000th, so a flood of connects does not flood the log.
        //
        // 가득 찼다. 소켓을 바로 닫는다(클라이언트는 reset을 본다). 연결이 몰려도 로그가 넘치지 않게 첫 번째와
        // 1000번째마다 로그를 남긴다.
        if (manager_.count() >= options_.max_sessions)
        {
            if (rejected_++ % 1000 == 0)
                server_log.warn("max_sessions ", options_.max_sessions, " reached: closing new connections (",
                                rejected_, " so far)");
            continue;
        }
        // add() counts it now and registers and starts it on its shard.
        // add()가 지금 세고, 샤드에서 등록하고 시작한다.
        manager_.add(std::make_shared<session>(std::move(socket), manager_, target, ctx_));
        next_shard_ = (next_shard_ + 1) % manager_.shard_count();
    }
}
