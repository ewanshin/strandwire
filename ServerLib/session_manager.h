#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "ServerLib/shard.h"
#include "common/lpn/frame_io.h"

class session;

// The shards and the counters every session shares. Holds no lock: each shard's sessions are
// touched only on that shard's thread, and everything that crosses threads is a post or an atomic.
//
// 샤드들과 모든 세션이 공유하는 카운터. 락이 없다: 각 샤드의 세션은 그 샤드의 스레드에서만 만지고,
// 스레드를 건너는 것은 모두 post이거나 atomic이다.
class session_manager
{
public:
    // shard_count is clamped to at least 1
    // shard_count는 최소 1로 보정한다
    explicit session_manager(unsigned shard_count);

    session_manager(const session_manager&) = delete;
    session_manager& operator=(const session_manager&) = delete;

    std::size_t shard_count() const noexcept
    {
        return shards_.size();
    }
    shard& shard_at(std::size_t i) noexcept
    {
        return *shards_[i];
    }

    // Any thread. Counts s at once, then registers and starts it on its own shard.
    // 어느 스레드에서든. s를 바로 세고, 자기 샤드에서 등록하고 시작한다.
    void add(std::shared_ptr<session> s);
    // Any thread. Sessions counted by add() and not yet closed.
    // 어느 스레드에서든. add()가 세고 아직 닫히지 않은 세션 수.
    std::size_t count() const noexcept
    {
        return live_.load(std::memory_order_relaxed);
    }

    // Any thread. Queues buf on every live session that has tunnel_id open: one post per shard,
    // not one per session. buf is a fully encoded packet.
    //
    // 어느 스레드에서든. tunnel_id가 열린 모든 살아 있는 세션의 큐에 buf를 넣는다. 세션마다가 아니라
    // 샤드마다 post 하나다. buf는 완전히 인코딩된 패킷이다.
    void broadcast(std::uint8_t tunnel_id, lpn::shared_buffer buf);
    // Any thread. Closes every live session on its own shard.
    // 어느 스레드에서든. 살아 있는 모든 세션을 각자의 샤드에서 닫는다.
    void close_all();

    // Id counters. Session ids number every connection; player ids are issued at login only.
    // Atomics because sessions call these from their shards, i.e. from any worker thread.
    //
    // id 카운터. 세션 id는 모든 연결에 번호를 매기고, 플레이어 id는 로그인 때만 발급한다.
    // 세션이 자기 샤드에서, 즉 어느 워커 스레드에서든 호출하므로 atomic이다.
    std::uint32_t next_session_id()
    {
        return next_session_id_++;
    }
    std::int32_t next_player_id()
    {
        return next_player_id_++;
    }

private:
    // declared before shards_, which keep a reference to it
    // shards_가 참조를 쥐므로 그보다 먼저 선언한다
    std::atomic<std::size_t> live_{0};
    std::vector<std::unique_ptr<shard>> shards_;
    std::atomic<std::uint32_t> next_session_id_{1};
    std::atomic<std::int32_t> next_player_id_{1};
};
