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

add_executable(test_compression test_compression.cpp)
target_link_libraries(test_compression PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_compression)

add_executable(test_sqlite_kv test_sqlite_kv.cpp)
target_link_libraries(test_sqlite_kv PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_sqlite_kv)

add_executable(test_crypto test_crypto.cpp)
target_link_libraries(test_crypto PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_crypto)

add_executable(test_key_vault test_key_vault.cpp)
target_link_libraries(test_key_vault PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_key_vault)

add_executable(test_sqlite_database test_sqlite_database.cpp)
target_link_libraries(test_sqlite_database PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_sqlite_database)

add_executable(test_migration test_migration.cpp)
target_link_libraries(test_migration PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_migration)

add_executable(test_ttl_cache test_ttl_cache.cpp)
target_link_libraries(test_ttl_cache PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_ttl_cache)

add_executable(test_rpc_transport test_rpc_transport.cpp)
target_link_libraries(test_rpc_transport PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_rpc_transport)

add_executable(test_rpc_bus_bridge test_rpc_bus_bridge.cpp)
target_link_libraries(test_rpc_bus_bridge PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_rpc_bus_bridge)

# V3-4: 插件清单 / 拓扑加载顺序 / CLI 子命令
add_executable(test_plugin_manifest test_plugin_manifest.cpp)
target_link_libraries(test_plugin_manifest PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_plugin_manifest)

add_executable(test_plugin_ordering test_plugin_ordering.cpp)
target_link_libraries(test_plugin_ordering PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_plugin_ordering)

add_executable(test_cli test_cli.cpp)
target_link_libraries(test_cli PRIVATE
  core::core project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_cli)

# V3-5: 进程级优雅停止令牌（仅依赖 core，stub 构建也会跑）
add_executable(test_stop_token test_stop_token.cpp)
target_link_libraries(test_stop_token PRIVATE
  core::core project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_stop_token)

add_executable(test_ai test_ai.cpp)
target_link_libraries(test_ai PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_ai)

# 崩溃捕获：辅助程序安装处理器后真实崩溃，主测试用 runProcess 拉起并检查产物。
add_executable(crash_probe crash_probe.cpp)
target_link_libraries(crash_probe PRIVATE
  foundation::foundation project_options project_sanitizers)

add_executable(test_crash_handler test_crash_handler.cpp)
target_link_libraries(test_crash_handler PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
target_compile_definitions(test_crash_handler PRIVATE
  CRASH_PROBE_PATH="$<TARGET_FILE:crash_probe>")
add_dependencies(test_crash_handler crash_probe)
gtest_discover_tests(test_crash_handler)

# 子进程测试辅助程序：不链接 foundation / gtest，仅标准库 + 编译选项。
add_executable(process_probe process_probe.cpp)
target_link_libraries(process_probe PRIVATE project_options)

add_executable(test_process test_process.cpp)
target_link_libraries(test_process PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
target_compile_definitions(test_process PRIVATE
  PROCESS_PROBE_PATH="$<TARGET_FILE:process_probe>")
add_dependencies(test_process process_probe)
gtest_discover_tests(test_process)

add_executable(test_file_watcher test_file_watcher.cpp)
target_link_libraries(test_file_watcher PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_file_watcher)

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

add_executable(test_http_core test_http_core.cpp)
target_link_libraries(test_http_core PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_http_core)

add_executable(test_http_stream test_http_stream.cpp)
target_link_libraries(test_http_stream PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_http_stream)

add_executable(test_http_file test_http_file.cpp)
target_link_libraries(test_http_file PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_http_file)

add_executable(test_http_routing test_http_routing.cpp)
target_link_libraries(test_http_routing PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
if(WIN32)
  # 仅测试内用原始回环 socket 验证字面 '+' query 解码。
  target_link_libraries(test_http_routing PRIVATE ws2_32)
endif()
gtest_discover_tests(test_http_routing)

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

# V3-4 加载顺序端到端：构建 alpha/beta 两个假插件 DLL + 清单，
# 断言宿主按 registerFactory 依赖拓扑排序后初始化（alpha 先于 beta）。
if(APPFW_USE_NLOHMANN)
  add_core_plugin(alpha fake_plugins/alpha_plugin.cpp)
  add_core_plugin(beta  fake_plugins/beta_plugin.cpp)
  add_executable(test_plugin_load_order test_plugin_load_order.cpp)
  target_link_libraries(test_plugin_load_order PRIVATE
    core::core project_options project_sanitizers GTest::gtest_main)
  target_compile_definitions(test_plugin_load_order PRIVATE
    APPFW_FAKE_PLUGIN_DIR="$<TARGET_FILE_DIR:plugin_alpha>")
  add_dependencies(test_plugin_load_order plugin_alpha plugin_beta)
  gtest_discover_tests(test_plugin_load_order)

  # V3-5: foreground 运行中停止 → 完整 init/shutdown/destroy 生命周期 + 逆序 destroy
  add_executable(test_plugin_destroy test_plugin_destroy.cpp)
  target_link_libraries(test_plugin_destroy PRIVATE
    core::core project_options project_sanitizers GTest::gtest_main)
  target_compile_definitions(test_plugin_destroy PRIVATE
    APPFW_FAKE_PLUGIN_DIR="$<TARGET_FILE_DIR:plugin_alpha>")
  add_dependencies(test_plugin_destroy plugin_alpha plugin_beta)
  gtest_discover_tests(test_plugin_destroy)
endif()
