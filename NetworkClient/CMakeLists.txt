add_executable(NetworkClient main.cpp client_session.cpp)
# The repository root, for "NetworkClient/..." includes.
# "NetworkClient/..." include를 위한 저장소 루트다.
target_include_directories(NetworkClient PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(NetworkClient PRIVATE wirecore::common wirecore::lpn ProtoLib wirecore::logging)
