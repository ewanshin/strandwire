// ChatServer: the LOBBY backend behind wirecore's GatewayServer. The chat service is ChatLib; the process lifecycle is
// backend_app (wirecore/backend/backend_app.h). This file reads chat_config.proto and makes the chat service of each
// shard.
//
// Exit codes: 0 success, 1 configuration or logger, 2 init_instance (the link port), 3 start.
//
// ChatServer: wirecore의 GatewayServer 뒤에 있는 LOBBY 뒷단. 채팅 서비스는 ChatLib이다. 프로세스 생명주기는
// backend_app(wirecore/backend/backend_app.h)이다. 이 파일은 chat_config.proto를 읽고 샤드마다 chat 서비스를
// 만든다.
//
// 종료 코드: 0 성공, 1 설정이나 로거, 2 init_instance(link 포트), 3 start.

#include <cstddef>
#include <iostream>
#include <memory>
#include <optional>
#include <string>

#include "ChatLib/chat_options.h"
#include "ChatLib/chat_service.h"
#include "ChatLib/chat_shared.h"
#include "wirecore/backend/backend_app.h"
#include "wirecore/common/console.h"

namespace
{

int exit_with(int code)
{
    std::cout << "[ChatServer] exited with code " << code << std::endl;
    return code;
}

} // namespace

int main(int argc, char* argv[])
{
    wirecore::console::init_utf8_output();
    wirecore::console::utf8_args args(argc, argv);

    // Filled by the loader. `shared` is made from it with the first service, and is declared before `app` so that it
    // outlives the services.
    //
    // loader가 채운다. `shared`는 첫 서비스를 만들 때 이것으로 만든다. 서비스보다 오래 살도록 `app`보다 먼저
    // 선언한다.
    chat_options options;
    std::optional<chat_shared> shared;
    wirecore::backend_app app(
        "ChatServer",
        [&options](const std::string& path)
        {
            return load_chat_file(path, options);
        },
        [&options, &shared](std::size_t shard_index, const wirecore::backend_config&)
        {
            if (!shared)
            {
                shared.emplace(options);
            }
            return std::make_unique<chat_service>(*shared, shard_index);
        },
        "            room {max_members}: room size limit, 1..65535, default 300\n"
        "            linger_ms: how long a session stays after its tunnel closes, 0 is off, default 30000\n");
    if (!app.pre_init_instance(args.argc(), args.argv()))
    {
        return exit_with(1);
    }
    if (!app.init_instance())
    {
        app.exit_instance();
        return exit_with(2);
    }
    // The shards exist and none of their threads runs yet.
    // 샤드는 있고 그 스레드는 아직 하나도 돌지 않는다.
    shared->attach(*app.server());
    if (!app.start())
    {
        app.exit_instance();
        return exit_with(3);
    }
    app.wait();
    app.stop();
    app.exit_instance();
    return exit_with(0);
}
