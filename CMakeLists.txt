# 3.21 = CMakePresets.json version 3. Ubuntu 22.04 LTS ships 3.22, so nothing newer is used.
cmake_minimum_required(VERSION 3.21)
project(strandwire LANGUAGES CXX)

# wirecore sets these only for its own folder, so strandwire sets them again for its targets.
# wirecore는 이 값을 자기 폴더에만 적용한다. 그래서 strandwire 타깃용으로 다시 설정한다.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wirecore/CMakeLists.txt)
  message(FATAL_ERROR "wirecore submodule is missing. Run: git submodule update --init --recursive")
endif()

# An imported target is visible only in the folder that finds it and below, so wirecore's find_package is not enough
# for LogLib.
#
# imported 타깃은 찾은 폴더와 그 아래에서만 보인다. 그래서 wirecore의 find_package만으로는 LogLib에 부족하다.
find_package(Threads REQUIRED)

# The shared server code and every third-party library (wirecore::asio, protobuf::libprotobuf, protobuf::protoc,
# spdlog's headers). It also builds EchoServer and GatewayServer.
#
# 공용 서버 코드와 모든 third-party 라이브러리다(wirecore::asio, protobuf::libprotobuf, protobuf::protoc,
# spdlog 헤더). EchoServer와 GatewayServer도 여기서 빌드한다.
add_subdirectory(third_party/wirecore)

add_library(netsys_options INTERFACE)
if(MSVC)
  target_compile_options(netsys_options INTERFACE /W4 /utf-8 /EHsc)
else()
  target_compile_options(netsys_options INTERFACE -Wall -Wextra)
endif()

add_subdirectory(common)
add_subdirectory(LogLib)
add_subdirectory(ProtoLib)
add_subdirectory(ServerLib)
add_subdirectory(ChatLib)
add_subdirectory(ChatServer)
add_subdirectory(NetworkServer)
add_subdirectory(NetworkClient)
add_subdirectory(DummyClient)

enable_testing()
add_subdirectory(tests)
