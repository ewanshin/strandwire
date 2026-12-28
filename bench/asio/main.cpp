// Comparison server for docs/benchmark.md, written the way asio's own chat_server example is: one
// io_context run by N threads, a strand per session, a room that holds every session under a mutex, and
// one async_write per queued frame. It speaks only what DummyClient needs (docs/specs/bench-servers.md).
//
// docs/benchmark.md의 비교 서버. asio의 chat_server 예제와 같은 모양으로 쓴다: N개 스레드가 돌리는
// io_context 하나, 세션마다 strand, 모든 세션을 mutex 아래에 두는 방, 큐의 프레임마다 async_write 하나.
// DummyClient에 필요한 것만 말한다(docs/specs/bench-servers.md).
#include "chat.pb.h"

#include <asio.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

using asio::ip::tcp;

constexpr std::uint8_t type_connect = 1;
constexpr std::uint8_t type_data = 3;
constexpr std::uint8_t type_heartbeat = 6;
constexpr std::uint8_t ping_req = 1;
constexpr std::uint8_t ping_res = 2;
constexpr std::uint8_t noop_req = 3;
constexpr std::uint8_t noop_res = 4;
constexpr std::uint8_t tunnel_lobby = 11;
// 0.0.11.1
constexpr std::uint64_t server_sid = 0x0000'0000'000B'0001;
constexpr std::uint32_t max_frame = 1u << 20;
// the limit NetworkServer (see tag v1.1.0) had when they were compared; here it counts the frame being written too
// 비교할 때 NetworkServer(v1.1.0 태그 참고)가 쓰던 한도. 여기서는 쓰고 있는 프레임도 센다
constexpr std::size_t max_send_queue = 256;

constexpr std::uint32_t fnv1a(std::string_view s)
{
    std::uint32_t h = 2166136261u;
    for (const char c : s)
    {
        h ^= static_cast<std::uint8_t>(c);
        h *= 16777619u;
    }
    return h;
}

constexpr std::uint32_t msgid_login_req = fnv1a("chat.login_req");
constexpr std::uint32_t msgid_login_res = fnv1a("chat.login_res");
constexpr std::uint32_t msgid_chat_req = fnv1a("chat.chat_req");
constexpr std::uint32_t msgid_chat_res = fnv1a("chat.chat_res");
constexpr std::uint32_t msgid_chat_noti = fnv1a("chat.chat_noti");

using frame = std::shared_ptr<const std::string>;

void put_be(std::string& out, std::uint64_t v, int bytes)
{
    for (int i = bytes - 1; i >= 0; --i)
        out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

std::uint32_t get_be32(const char* p)
{
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
        v = (v << 8) | static_cast<std::uint8_t>(p[i]);
    return v;
}

frame make_heartbeat(std::uint8_t sub)
{
    auto out = std::make_shared<std::string>();
    put_be(*out, 2, 4);
    out->push_back(static_cast<char>(type_heartbeat));
    out->push_back(static_cast<char>(sub));
    return out;
}

frame make_connect_accept()
{
    auto out = std::make_shared<std::string>();
    put_be(*out, 10, 4);
    out->push_back(static_cast<char>(type_connect));
    out->push_back(static_cast<char>(tunnel_lobby));
    put_be(*out, server_sid, 8);
    return out;
}

frame make_data(std::uint32_t msgid, const google::protobuf::MessageLite& m)
{
    const std::string body = m.SerializeAsString();
    auto out = std::make_shared<std::string>();
    out->reserve(18 + body.size());
    put_be(*out, 14 + body.size(), 4);
    out->push_back(static_cast<char>(type_data));
    out->push_back(static_cast<char>(tunnel_lobby));
    put_be(*out, server_sid, 8);
    put_be(*out, msgid, 4);
    out->append(body);
    return out;
}

class session;

// Every session with the LOBBY tunnel open. deliver() hands the frame to each session's strand.
// LOBBY 터널을 연 모든 세션. deliver()는 프레임을 세션마다 그 strand에 넘긴다.
class room
{
public:
    void join(const std::shared_ptr<session>& s);
    void leave(const std::shared_ptr<session>& s);
    void deliver(const frame& f);

private:
    std::mutex mutex_;
    std::set<std::shared_ptr<session>> members_;
};

std::atomic<std::int32_t> next_player_id{0};

class session : public std::enable_shared_from_this<session>
{
public:
    session(tcp::socket socket, room& r)
        : socket_(std::move(socket)),
          room_(r)
    {}

    void start()
    {
        read_header();
    }

    // Any thread. Runs send() on this session's strand.
    // 아무 스레드. 이 세션의 strand에서 send()를 실행한다.
    void deliver(const frame& f)
    {
        asio::post(socket_.get_executor(),
                   [self = shared_from_this(), f]
                   {
                       self->send(f);
                   });
    }

private:
    void read_header()
    {
        asio::async_read(socket_, asio::buffer(header_),
                         [self = shared_from_this()](std::error_code ec, std::size_t)
                         {
                             if (ec)
                             {
                                 self->stop();
                                 return;
                             }
                             const std::uint32_t len = get_be32(self->header_.data());
                             if (len < 2 || len > max_frame)
                             {
                                 self->stop();
                                 return;
                             }
                             self->body_.resize(len);
                             self->read_body();
                         });
    }

    void read_body()
    {
        asio::async_read(socket_, asio::buffer(body_),
                         [self = shared_from_this()](std::error_code ec, std::size_t)
                         {
                             if (ec)
                             {
                                 self->stop();
                                 return;
                             }
                             self->handle_frame();
                             if (self->open_)
                                 self->read_header();
                         });
    }

    void handle_frame()
    {
        const auto type = static_cast<std::uint8_t>(body_[0]);
        const auto param = static_cast<std::uint8_t>(body_[1]);
        if (type == type_heartbeat)
        {
            if (param == noop_req)
                send(make_heartbeat(noop_res));
            else if (param == ping_req)
                send(make_heartbeat(ping_res));
            return;
        }
        if (param != tunnel_lobby || body_.size() < 10)
            return;
        if (type == type_connect)
        {
            if (!tunnel_open_)
            {
                tunnel_open_ = true;
                room_.join(shared_from_this());
            }
            send(make_connect_accept());
            return;
        }
        // a DATA without msgid only refreshes liveness
        // msgid 없는 DATA는 생존 갱신일 뿐이다
        if (type != type_data || !tunnel_open_ || body_.size() < 14)
            return;
        const std::uint32_t msgid = get_be32(body_.data() + 10);
        const char* payload = body_.data() + 14;
        const int size = static_cast<int>(body_.size() - 14);
        if (msgid == msgid_login_req)
        {
            chat::login_req req;
            if (!req.ParseFromArray(payload, size))
            {
                stop();
                return;
            }
            name_ = req.name();
            player_id_ = ++next_player_id;
            chat::login_res res;
            res.set_error_code_(0);
            res.set_player_id(player_id_);
            send(make_data(msgid_login_res, res));
        }
        else if (msgid == msgid_chat_req)
        {
            chat::chat_req req;
            if (!req.ParseFromArray(payload, size))
            {
                stop();
                return;
            }
            chat::chat_res res;
            res.set_error_code_(0);
            send(make_data(msgid_chat_res, res));
            chat::chat_noti noti;
            noti.set_player_id(player_id_);
            noti.set_name(name_);
            noti.set_text(req.text());
            room_.deliver(make_data(msgid_chat_noti, noti));
        }
    }

    // Strand only. Starts a write when none is in flight.
    // strand 전용. 진행 중인 쓰기가 없으면 쓰기를 시작한다.
    void send(const frame& f)
    {
        if (!open_)
            return;
        if (queue_.size() >= max_send_queue)
        {
            stop();
            return;
        }
        const bool idle = queue_.empty();
        queue_.push_back(f);
        if (idle)
            write();
    }

    void write()
    {
        asio::async_write(socket_, asio::buffer(*queue_.front()),
                          [self = shared_from_this()](std::error_code ec, std::size_t)
                          {
                              if (ec)
                              {
                                  self->stop();
                                  return;
                              }
                              self->queue_.pop_front();
                              if (!self->queue_.empty())
                                  self->write();
                          });
    }

    void stop()
    {
        if (!open_)
            return;
        open_ = false;
        if (tunnel_open_)
            room_.leave(shared_from_this());
        std::error_code ignored;
        socket_.close(ignored);
    }

    tcp::socket socket_;
    room& room_;
    std::array<char, 4> header_{};
    std::string body_;
    std::deque<frame> queue_;
    std::string name_;
    std::int32_t player_id_ = 0;
    bool tunnel_open_ = false;
    bool open_ = true;
};

void room::join(const std::shared_ptr<session>& s)
{
    std::lock_guard lock(mutex_);
    members_.insert(s);
}

void room::leave(const std::shared_ptr<session>& s)
{
    std::lock_guard lock(mutex_);
    members_.erase(s);
}

void room::deliver(const frame& f)
{
    std::lock_guard lock(mutex_);
    for (const auto& s : members_)
        s->deliver(f);
}

void accept(tcp::acceptor& acceptor, asio::io_context& io, room& r)
{
    acceptor.async_accept(asio::make_strand(io),
                          [&acceptor, &io, &r](std::error_code ec, tcp::socket socket)
                          {
                              if (!ec)
                              {
                                  socket.set_option(tcp::no_delay(true));
                                  std::make_shared<session>(std::move(socket), r)->start();
                              }
                              accept(acceptor, io, r);
                          });
}

} // namespace

int main(int argc, char** argv)
{
    std::string ip = "127.0.0.1";
    unsigned short port = 18765;
    int threads = 1;
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const std::string_view key = argv[i];
        if (key == "--ip")
            ip = argv[i + 1];
        else if (key == "--port")
            port = static_cast<unsigned short>(std::atoi(argv[i + 1]));
        else if (key == "--threads")
            threads = std::atoi(argv[i + 1]);
        else
        {
            std::cerr << "usage: asio_chat [--ip 127.0.0.1] [--port 18765] [--threads 1]\n";
            return 1;
        }
    }
    if (threads < 1)
        threads = 1;

    asio::io_context io;
    tcp::acceptor acceptor(io, tcp::endpoint(asio::ip::make_address(ip), port));
    room r;
    accept(acceptor, io, r);

    asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait(
        [&io](std::error_code, int)
        {
            io.stop();
        });

    std::vector<std::thread> pool;
    for (int i = 1; i < threads; ++i)
        pool.emplace_back(
            [&io]
            {
                io.run();
            });
    io.run();
    for (auto& t : pool)
        t.join();
    return 0;
}
