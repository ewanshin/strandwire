# Static library holding the code generated from the .proto files in this folder.
# Generated sources live in the build tree and are never committed.
set(STRANDWIRE_PROTO_FILES
    chat.proto
    chat_config.proto
    error_code.proto
)

set(_gen_dir ${CMAKE_CURRENT_BINARY_DIR}/gen)
# chat_config.proto imports wirecore's base_config.proto, whose generated code is in wirecore::proto.
# chat_config.proto는 wirecore의 base_config.proto를 import한다. 그 생성 코드는 wirecore::proto에 있다.
set(_wirecore_proto_dir ${PROJECT_SOURCE_DIR}/third_party/wirecore/wirecore/proto)
file(MAKE_DIRECTORY ${_gen_dir})

set(_gen_sources "")
foreach(_proto IN LISTS STRANDWIRE_PROTO_FILES)
  get_filename_component(_name ${_proto} NAME_WE)
  set(_cc ${_gen_dir}/${_name}.pb.cc)
  set(_h ${_gen_dir}/${_name}.pb.h)
  add_custom_command(
    OUTPUT ${_cc} ${_h}
    COMMAND protobuf::protoc
            --cpp_out=${_gen_dir}
            -I ${CMAKE_CURRENT_SOURCE_DIR}
            -I ${_wirecore_proto_dir}
            ${CMAKE_CURRENT_SOURCE_DIR}/${_proto}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${_proto} ${_wirecore_proto_dir}/base_config.proto protobuf::protoc
    COMMENT "protoc ${_proto}"
    VERBATIM)
  list(APPEND _gen_sources ${_cc} ${_h})
endforeach()

add_library(ProtoLib STATIC ${_gen_sources} ${STRANDWIRE_PROTO_FILES})
# Include generated headers as "chat.pb.h". SYSTEM keeps generated-code warnings out of /W4 consumers.
target_include_directories(ProtoLib SYSTEM PUBLIC ${_gen_dir})
target_link_libraries(ProtoLib PUBLIC protobuf::libprotobuf wirecore::proto)
if(MSVC)
  target_compile_options(ProtoLib PRIVATE /w /utf-8)
else()
  target_compile_options(ProtoLib PRIVATE -w)
endif()

# Read by tests/CMakeLists.txt: check_vs_sync compares this list with ProtoLib.vcxproj.
set_target_properties(ProtoLib PROPERTIES STRANDWIRE_PROTO_FILES "${STRANDWIRE_PROTO_FILES}")
