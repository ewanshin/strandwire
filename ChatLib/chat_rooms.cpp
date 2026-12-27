#include "ChatLib/chat_rooms.h"

#include <algorithm>
#include <iterator>

#include "wirecore/lpn/wire.h"

namespace
{

constexpr auto LOBBY = static_cast<std::uint8_t>(wirecore::lpn::tunnel::lobby);

} // namespace

// A rejected join leaves no empty room behind.
// 거절된 입장은 빈 방을 남기지 않는다.
chat_rooms::join_result chat_rooms::join(std::int32_t room_id, const wirecore::session_key& k, std::uint64_t ticket,
                                         std::size_t from, std::size_t max_members, std::size_t shard_count)
{
    const auto it = owned_.find(room_id);
    if (it != owned_.end())
    {
        owned_room& r = it->second;
        if (r.members.contains(k))
        {
            return {r.members.size(), false};
        }
        if (r.members.size() >= max_members)
        {
            return {0, false};
        }
        r.members.emplace(k, member{from, ticket});
        ++r.per_shard[from];
        return {r.members.size(), true};
    }
    if (max_members == 0)
    {
        return {0, false};
    }
    owned_room& r = owned_[room_id];
    r.per_shard.assign(shard_count, 0);
    r.members.emplace(k, member{from, ticket});
    ++r.per_shard[from];
    return {1, true};
}

bool chat_rooms::leave(std::int32_t room_id, const wirecore::session_key& k, std::uint64_t ticket)
{
    const auto it = owned_.find(room_id);
    if (it == owned_.end())
    {
        return false;
    }
    owned_room& r = it->second;
    const auto m = r.members.find(k);
    if (m == r.members.end() || m->second.ticket != ticket)
    {
        return false;
    }
    --r.per_shard[m->second.shard];
    r.members.erase(m);
    if (r.members.empty())
    {
        owned_.erase(it);
    }
    return true;
}

bool chat_rooms::has(std::int32_t room_id, const wirecore::session_key& k) const
{
    const auto it = owned_.find(room_id);
    return it != owned_.end() && it->second.members.contains(k);
}

const std::vector<std::uint32_t>* chat_rooms::shards_of(std::int32_t room_id) const
{
    const auto it = owned_.find(room_id);
    return it == owned_.end() ? nullptr : &it->second.per_shard;
}

std::vector<chat_rooms::room_count> chat_rooms::counts() const
{
    std::vector<room_count> out;
    out.reserve(owned_.size());
    for (const auto& [room_id, r] : owned_)
    {
        out.push_back({room_id, r.members.size()});
    }
    return out;
}

void chat_rooms::local_add(std::int32_t room_id, const wirecore::session_key& k)
{
    std::vector<gateway_members>& gateways = local_[room_id];
    auto g = std::find_if(gateways.begin(), gateways.end(),
                          [&](const gateway_members& m)
                          {
                              return m.gateway == k.gateway;
                          });
    if (g == gateways.end())
    {
        g = gateways.insert(gateways.end(), gateway_members{k.gateway, {}});
    }
    std::vector<std::uint32_t>& ctxs = g->ctxs;
    const auto pos = std::lower_bound(ctxs.begin(), ctxs.end(), k.ctx);
    if (pos == ctxs.end() || *pos != k.ctx)
    {
        ctxs.insert(pos, k.ctx);
    }
}

void chat_rooms::local_remove(std::int32_t room_id, const wirecore::session_key& k)
{
    const auto it = local_.find(room_id);
    if (it == local_.end())
    {
        return;
    }
    std::vector<gateway_members>& gateways = it->second;
    const auto g = std::find_if(gateways.begin(), gateways.end(),
                                [&](const gateway_members& m)
                                {
                                    return m.gateway == k.gateway;
                                });
    if (g == gateways.end())
    {
        return;
    }
    std::vector<std::uint32_t>& ctxs = g->ctxs;
    const auto pos = std::lower_bound(ctxs.begin(), ctxs.end(), k.ctx);
    if (pos != ctxs.end() && *pos == k.ctx)
    {
        ctxs.erase(pos);
    }
    if (ctxs.empty())
    {
        gateways.erase(g);
    }
    if (gateways.empty())
    {
        local_.erase(it);
    }
}

void chat_rooms::multicast(wirecore::backend_shard& shard, std::int32_t room_id, std::span<const char> payload,
                           const wirecore::session_key* except)
{
    const auto it = local_.find(room_id);
    if (it == local_.end())
    {
        return;
    }
    for (const gateway_members& g : it->second)
    {
        std::span<const std::uint32_t> ctxs = g.ctxs;
        if (except != nullptr && except->gateway == g.gateway &&
            std::binary_search(g.ctxs.begin(), g.ctxs.end(), except->ctx))
        {
            scratch_.clear();
            std::copy_if(g.ctxs.begin(), g.ctxs.end(), std::back_inserter(scratch_),
                         [&](std::uint32_t c)
                         {
                             return c != except->ctx;
                         });
            if (scratch_.empty())
            {
                continue;
            }
            ctxs = scratch_;
        }
        shard.send_multicast(g.gateway, LOBBY, ctxs, payload);
    }
}
