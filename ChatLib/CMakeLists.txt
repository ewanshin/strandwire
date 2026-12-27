# ChatServer's LOBBY service on wirecore's backend. It uses only wirecore's headers and libraries, never ServerLib,
# common or LogLib: both trees define a server_log macro.
#
# wirecore 뒷단 위의 ChatServer LOBBY 서비스. wirecore의 헤더와 라이브러리만 쓰고 ServerLib, common, LogLib은 쓰지
# 않는다. 두 트리 모두 server_log 매크로를 정의한다.
add_library(ChatLib STATIC
    chat_options.cpp
    chat_rooms.cpp
    chat_service.cpp
    chat_shared.cpp
)
target_include_directories(ChatLib PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(ChatLib PUBLIC ProtoLib wirecore::backend PRIVATE netsys_options)
