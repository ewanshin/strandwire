add_executable(ChatServer main.cpp)
target_link_libraries(ChatServer PRIVATE ChatLib wirecore::common strandwire_options)
