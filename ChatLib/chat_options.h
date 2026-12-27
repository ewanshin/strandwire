#pragma once

// ChatServer's environment file (ProtoLib/chat_config.proto): the keys every wirecore backend has go to
// backend_app, the room keys to chat_options.
//
// ChatServer의 환경 파일(ProtoLib/chat_config.proto). 모든 wirecore 뒷단의 키는 backend_app에 가고, 방 키는
// chat_options에 간다.

#include <cstddef>
#include <string>

#include "wirecore/backend/backend_app.h"

// The chat part of chat_config, checked.
// chat_config에서 채팅의 몫을 검사한 것.
struct chat_options
{
    std::size_t max_members = 300; // room size limit, 1..65535 / 방 인원 한도, 1..65535
};

// Reads the file at `path` (throws wirecore::config_error when it cannot be read or does not match the schema).
// linger_ms absent gives 30000. A wrong room.max_members adds a line to the result's problems and leaves `out` at
// its default.
//
// `path`의 파일을 읽는다(읽을 수 없거나 스키마에 맞지 않으면 wirecore::config_error를 던진다). linger_ms가 없으면
// 30000이다. room.max_members가 틀리면 결과의 problems에 한 줄을 더하고 `out`은 기본값으로 둔다.
wirecore::backend_file load_chat_file(const std::string& path, chat_options& out);
