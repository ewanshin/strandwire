#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ChatLib/chat_options.h"
#include "wirecore/backend/backend_server.h"
#include "wirecore/backend/backend_shard.h"

class chat_service;

// What the chat_service of every shard shares: the options, the player id counter, and the way to the other shards.
// After attach() everything here is read-only except the counter, which is an atomic.
//
// 모든 샤드의 chat_service가 함께 쓰는 것: 옵션, 플레이어 id 카운터, 다른 샤드로 가는 길.
// attach() 뒤에는 카운터를 빼고 모두 읽기 전용이다. 카운터는 atomic이다.
class chat_shared
{
public:
    explicit chat_shared(chat_options o);

    chat_shared(const chat_shared&) = delete;
    chat_shared& operator=(const chat_shared&) = delete;

    // Once, after backend_app::init_instance() (the shards exist) and before start() (no shard thread runs yet).
    // Throws std::logic_error when called twice, std::invalid_argument when a shard's service is not a chat_service.
    //
    // backend_app::init_instance() 뒤(샤드가 있다), start() 전(샤드 스레드가 아직 없다)에 한 번 부른다.
    // 두 번 부르면 std::logic_error, 샤드의 서비스가 chat_service가 아니면 std::invalid_argument를 던진다.
    void attach(wirecore::backend_server& server);

    // Any thread. 1, 2, 3, ... across all shards.
    // 어느 스레드에서든. 모든 샤드에 걸쳐 1, 2, 3, ...
    std::int32_t next_player_id()
    {
        return next_player_id_.fetch_add(1, std::memory_order_relaxed);
    }

    const chat_options& options() const noexcept
    {
        return options_;
    }

    // The rest only after attach().
    // 나머지는 attach() 뒤에만 쓴다.
    std::size_t shard_count() const noexcept
    {
        return shards_.size();
    }
    // Post to shard(i).executor() to reach service(i); call service(i) only on that shard's thread.
    // service(i)에 닿으려면 shard(i).executor()로 post한다. service(i)는 그 샤드의 스레드에서만 부른다.
    wirecore::backend_shard& shard(std::size_t i)
    {
        return *shards_[i];
    }
    chat_service& service(std::size_t i)
    {
        return *services_[i];
    }
    // The shard that owns a room and alone keeps its member list.
    // 방을 맡아 홀로 멤버 목록을 가지는 샤드.
    std::size_t room_owner(std::int32_t room_id) const noexcept
    {
        return static_cast<std::uint32_t>(room_id) % shards_.size();
    }

private:
    chat_options options_;
    std::vector<wirecore::backend_shard*> shards_;
    std::vector<chat_service*> services_;
    std::atomic<std::int32_t> next_player_id_{1};
};
