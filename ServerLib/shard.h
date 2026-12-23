#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <asio.hpp>

#include "common/lpn/frame_io.h"

class session;

// One worker thread's share of the server: an io_context run by exactly that thread, and the
// sessions that live on it. Everything below except executor() and io() is called only on the
// shard's own thread, so none of it needs a lock and a session needs no strand.
//
// 서버에서 워커 스레드 하나의 몫: 그 스레드 하나만 돌리는 io_context와 그 위에 사는 세션들.
// executor()와 io()를 뺀 아래의 모든 것은 샤드 자신의 스레드에서만 부른다. 그래서 락이 필요 없고
// 세션에 strand가 필요 없다.
class shard
{
public:
    using executor_type = asio::io_context::executor_type;

    // live counts every session on every shard; add() raises it in session_manager, remove() lowers it
    // live는 모든 샤드의 세션을 센다. session_manager의 add()가 올리고 remove()가 내린다
    explicit shard(std::atomic<std::size_t>& live);

    shard(const shard&) = delete;
    shard& operator=(const shard&) = delete;

    asio::io_context& io() noexcept
    {
        return io_;
    }
    executor_type executor() noexcept
    {
        return io_.get_executor();
    }

    // Shard thread only. The map holds the one strong reference that keeps a live session alive.
    // 샤드 스레드 전용. 맵이 살아 있는 세션을 살려 두는 강한 참조 하나를 쥔다.
    void add(std::shared_ptr<session> s);
    // Shard thread only. Called by session::close(); safe in the middle of a loop over the sessions.
    // 샤드 스레드 전용. session::close()가 부른다. 세션을 도는 루프 도중에도 안전하다.
    void remove(std::uint32_t id);

    // Shard thread only. Queues buf on every session here that has tunnel_id open.
    // 샤드 스레드 전용. 여기 있는 세션 중 tunnel_id가 열린 모든 세션의 큐에 buf를 넣는다.
    void broadcast_local(std::uint8_t tunnel_id, const lpn::shared_buffer& buf);
    // Shard thread only. Closes every session here.
    // 샤드 스레드 전용. 여기 있는 모든 세션을 닫는다.
    void close_all_local();

    // Shard thread only. s has frames queued and no write in flight: it is written at the next
    // flush, which runs after the handlers already queued on this io_context.
    //
    // 샤드 스레드 전용. s에 큐에 쌓인 프레임이 있고 진행 중인 쓰기가 없다. 다음 flush에서 쓴다.
    // flush는 이 io_context에 이미 쌓인 핸들러들 뒤에 실행된다.
    void want_flush(std::shared_ptr<session> s);

private:
    void flush();
    void drop_removed();

    // concurrency hint 1: only one thread runs it
    // 동시성 힌트 1: 스레드 하나만 돌린다
    asio::io_context io_{1};
    std::atomic<std::size_t>& live_;
    std::unordered_map<std::uint32_t, std::shared_ptr<session>> sessions_;
    // set while a loop walks sessions_; remove() then defers the erase to removed_
    // 루프가 sessions_를 도는 동안 켜진다. 그때 remove()는 지우기를 removed_로 미룬다
    bool iterating_ = false;
    std::vector<std::uint32_t> removed_;
    // sessions waiting for the next flush, and whether that flush is already posted
    // 다음 flush를 기다리는 세션들, 그리고 그 flush가 이미 post됐는지
    std::vector<std::shared_ptr<session>> dirty_;
    bool flush_posted_ = false;
};
