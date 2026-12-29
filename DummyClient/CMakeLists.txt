add_executable(DummyClient main.cpp client_options.cpp dummy_session.cpp progress.cpp)
# The repository root, for "DummyClient/..." includes.
# "DummyClient/..." include를 위한 저장소 루트다.
target_include_directories(DummyClient PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(DummyClient PRIVATE wirecore::common wirecore::lpn ProtoLib wirecore::logging)
