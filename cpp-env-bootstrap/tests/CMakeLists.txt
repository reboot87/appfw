# 测试框架：优先用 FetchContent 拉 GTest，也可用 vcpkg/系统包
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)  # Windows CRT 一致
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

add_executable(test_infra test_service_registry.cpp test_event_bus.cpp)
target_link_libraries(test_infra PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_infra)

add_executable(test_foundation test_foundation.cpp)
target_link_libraries(test_foundation PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_foundation)

add_executable(test_utils test_utils.cpp)
target_link_libraries(test_utils PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_utils)

add_executable(test_concurrency test_concurrency.cpp)
target_link_libraries(test_concurrency PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_concurrency)

add_executable(test_io test_io.cpp)
target_link_libraries(test_io PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_io)

add_executable(test_json test_json.cpp)
target_link_libraries(test_json PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_json)

add_executable(test_json_rpc test_json_rpc.cpp)
target_link_libraries(test_json_rpc PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_json_rpc)

add_executable(test_websocket test_websocket.cpp)
target_link_libraries(test_websocket PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_websocket)

# WebSocket 端到端冒烟：C++ echo/rpc 服务器 + Node 内置 WebSocket 客户端
add_executable(ws_echo_server ws_echo_server.cpp)
target_link_libraries(ws_echo_server PRIVATE
  foundation::foundation project_options project_sanitizers)

find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE AND APPFW_USE_IXWEBSOCKET AND APPFW_USE_NLOHMANN)
  add_test(NAME WebSocket.Smoke
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/smoke_ws.mjs $<TARGET_FILE:ws_echo_server>)
endif()

if(BUILD_PLUGIN_NETWORK)
  add_plugin_test(network lifecycle test_network_lifecycle.cpp)
endif()
