# ChatServer's LOBBY service on wirecore's backend. A library, so that the tests run it in process.
# wirecore 뒷단 위의 ChatServer LOBBY 서비스. 라이브러리라서 테스트가 같은 프로세스에서 돌린다.
add_library(ChatLib STATIC
    chat_options.cpp
    chat_rooms.cpp
    chat_service.cpp
    chat_shared.cpp
)
target_include_directories(ChatLib PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(ChatLib PUBLIC ProtoLib wirecore::backend PRIVATE strandwire_options)
