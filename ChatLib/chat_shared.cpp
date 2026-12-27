#include "ChatLib/chat_shared.h"

#include <stdexcept>
#include <string>
#include <utility>

#include "ChatLib/chat_service.h"

chat_shared::chat_shared(chat_options o)
    : options_(std::move(o))
{}

// The services are looked up here, on the main thread, so that no shard ever calls another shard's service().
// 서비스는 여기, 메인 스레드에서 찾아 둔다. 그래서 어느 샤드도 다른 샤드의 service()를 부르지 않는다.
void chat_shared::attach(wirecore::backend_server& server)
{
    if (!shards_.empty())
    {
        throw std::logic_error("chat_shared::attach called twice");
    }
    std::vector<wirecore::backend_shard*> shards;
    std::vector<chat_service*> services;
    for (std::size_t i = 0; i < server.shard_count(); ++i)
    {
        wirecore::backend_shard& sh = server.shard(i);
        auto* service = dynamic_cast<chat_service*>(&sh.service());
        if (service == nullptr)
        {
            throw std::invalid_argument("chat_shared::attach: shard " + std::to_string(i) + " is not a chat_service");
        }
        shards.push_back(&sh);
        services.push_back(service);
    }
    shards_ = std::move(shards);
    services_ = std::move(services);
}
