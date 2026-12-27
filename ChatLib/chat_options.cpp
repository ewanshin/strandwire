#include "ChatLib/chat_options.h"

#include <cstdint>

#include "chat_config.pb.h"
#include "wirecore/app/server_config.h"

namespace
{

constexpr std::uint32_t DEFAULT_LINGER_MS = 30000;
// join_room_res and room_list_res carry it as int32; the single server has the same limit
// join_room_res와 room_list_res가 int32로 싣는다. 단일 서버도 같은 한도를 둔다
constexpr std::uint32_t MAX_ROOM_MEMBERS = 65535;

} // namespace

wirecore::backend_file load_chat_file(const std::string& path, chat_options& out)
{
    strandwire::config::chat_config c;
    wirecore::read_config_file(path, c);
    wirecore::backend_file file{c.log(), c.link(), c.bind_port(), c.session_timeout_ms(), c.threads(), {}};
    // Explicit 0 is kept: wirecore reads it as off.
    // 명시한 0은 그대로 둔다. wirecore는 그것을 끈 것으로 읽는다.
    file.linger_ms = c.has_linger_ms() ? c.linger_ms() : DEFAULT_LINGER_MS;
    out = chat_options{};
    if (c.room().has_max_members())
    {
        const std::uint32_t m = c.room().max_members();
        if (m == 0)
        {
            file.problems.push_back("room.max_members: must be 1 or more");
        }
        else if (m > MAX_ROOM_MEMBERS)
        {
            file.problems.push_back("room.max_members: must be " + std::to_string(MAX_ROOM_MEMBERS) + " or less, got " +
                                    std::to_string(m));
        }
        else
        {
            out.max_members = m;
        }
    }
    return file;
}
