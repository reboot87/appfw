# 测试框架：优先用 FetchContent 拉 GTest，也可用 vcpkg/系统包
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)  # Windows CRT 一致
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

# V3-6: CTest 标签分层封装。label ∈ {unit, integration, e2e}。
#   unit        — 进程内单组件，无网络 / 无子进程
#   integration — 进程内多组件协作或本地回环网络（RPC/HTTP/WebSocket/插件加载）
#   e2e         — 真实子进程或外部客户端
# 不带 -L 时 ctest 仍跑全量，保证无漏；按层选择用 ctest -L <label>。
function(appfw_gtest target label)
  gtest_discover_tests(${target} PROPERTIES LABELS "${label}")
endfunction()

add_executable(test_infra test_service_registry.cpp test_event_bus.cpp)
target_link_libraries(test_infra PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_infra unit)

add_executable(test_foundation test_foundation.cpp)
target_link_libraries(test_foundation PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_foundation unit)

add_executable(test_utils test_utils.cpp)
target_link_libraries(test_utils PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_utils unit)

add_executable(test_concurrency test_concurrency.cpp)
target_link_libraries(test_concurrency PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_concurrency unit)

add_executable(test_io test_io.cpp)
target_link_libraries(test_io PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_io unit)

add_executable(test_compression test_compression.cpp)
target_link_libraries(test_compression PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_compression unit)

add_executable(test_sqlite_kv test_sqlite_kv.cpp)
target_link_libraries(test_sqlite_kv PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_sqlite_kv unit)

add_executable(test_crypto test_crypto.cpp)
target_link_libraries(test_crypto PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_crypto unit)

add_executable(test_key_vault test_key_vault.cpp)
target_link_libraries(test_key_vault PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_key_vault unit)

add_executable(test_sqlite_database test_sqlite_database.cpp)
target_link_libraries(test_sqlite_database PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_sqlite_database unit)

add_executable(test_migration test_migration.cpp)
target_link_libraries(test_migration PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_migration unit)

add_executable(test_ttl_cache test_ttl_cache.cpp)
target_link_libraries(test_ttl_cache PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_ttl_cache unit)

add_executable(test_rpc_transport test_rpc_transport.cpp)
target_link_libraries(test_rpc_transport PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_rpc_transport integration)

add_executable(test_rpc_bus_bridge test_rpc_bus_bridge.cpp)
target_link_libraries(test_rpc_bus_bridge PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_rpc_bus_bridge integration)

# V3-4: 插件清单 / 拓扑加载顺序 / CLI 子命令
add_executable(test_plugin_manifest test_plugin_manifest.cpp)
target_link_libraries(test_plugin_manifest PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_plugin_manifest unit)

add_executable(test_plugin_ordering test_plugin_ordering.cpp)
target_link_libraries(test_plugin_ordering PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_plugin_ordering unit)

add_executable(test_cli test_cli.cpp)
target_link_libraries(test_cli PRIVATE
  core::core project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_cli unit)

# V3-5: 进程级优雅停止令牌（仅依赖 core，stub 构建也会跑）
add_executable(test_stop_token test_stop_token.cpp)
target_link_libraries(test_stop_token PRIVATE
  core::core project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_stop_token unit)

add_executable(test_ai test_ai.cpp)
target_link_libraries(test_ai PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_ai unit)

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
appfw_gtest(test_crash_handler unit)

# 子进程测试辅助程序：不链接 foundation / gtest，仅标准库 + 编译选项。
add_executable(process_probe process_probe.cpp)
target_link_libraries(process_probe PRIVATE project_options)

add_executable(test_process test_process.cpp)
target_link_libraries(test_process PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
target_compile_definitions(test_process PRIVATE
  PROCESS_PROBE_PATH="$<TARGET_FILE:process_probe>")
add_dependencies(test_process process_probe)
appfw_gtest(test_process unit)

add_executable(test_file_watcher test_file_watcher.cpp)
target_link_libraries(test_file_watcher PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_file_watcher unit)

add_executable(test_json test_json.cpp)
target_link_libraries(test_json PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_json unit)

add_executable(test_json_rpc test_json_rpc.cpp)
target_link_libraries(test_json_rpc PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_json_rpc unit)

add_executable(test_websocket test_websocket.cpp)
target_link_libraries(test_websocket PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_websocket integration)

add_executable(test_http_core test_http_core.cpp)
target_link_libraries(test_http_core PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_http_core integration)

add_executable(test_http_stream test_http_stream.cpp)
target_link_libraries(test_http_stream PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_http_stream integration)

add_executable(test_http_file test_http_file.cpp)
target_link_libraries(test_http_file PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
appfw_gtest(test_http_file integration)

add_executable(test_http_routing test_http_routing.cpp)
target_link_libraries(test_http_routing PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
if(WIN32)
  # 仅测试内用原始回环 socket 验证字面 '+' query 解码。
  target_link_libraries(test_http_routing PRIVATE ws2_32)
endif()
appfw_gtest(test_http_routing integration)

# WebSocket 端到端冒烟：C++ echo/rpc 服务器 + Node 内置 WebSocket 客户端
add_executable(ws_echo_server ws_echo_server.cpp)
target_link_libraries(ws_echo_server PRIVATE
  foundation::foundation project_options project_sanitizers)

find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE AND APPFW_USE_IXWEBSOCKET AND APPFW_USE_NLOHMANN)
  add_test(NAME WebSocket.Smoke
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/smoke_ws.mjs $<TARGET_FILE:ws_echo_server>)
  set_tests_properties(WebSocket.Smoke PROPERTIES LABELS "e2e")
endif()

if(BUILD_PLUGIN_NETWORK)
  add_plugin_test(network lifecycle test_network_lifecycle.cpp)
  set_tests_properties(network.lifecycle PROPERTIES LABELS "integration")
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
  appfw_gtest(test_plugin_load_order integration)

  # V3-5: foreground 运行中停止 → 完整 init/shutdown/destroy 生命周期 + 逆序 destroy
  add_executable(test_plugin_destroy test_plugin_destroy.cpp)
  target_link_libraries(test_plugin_destroy PRIVATE
    core::core project_options project_sanitizers GTest::gtest_main)
  target_compile_definitions(test_plugin_destroy PRIVATE
    APPFW_FAKE_PLUGIN_DIR="$<TARGET_FILE_DIR:plugin_alpha>")
  add_dependencies(test_plugin_destroy plugin_alpha plugin_beta)
  appfw_gtest(test_plugin_destroy integration)

  # V3-8: 一 DLL 多插件 + 数组清单端到端（multi_plugin.dll 注册 multi_a / multi_b）
  add_core_plugin(multi fake_plugins/multi_plugin.cpp)
  add_executable(test_plugin_multi test_plugin_multi.cpp)
  target_link_libraries(test_plugin_multi PRIVATE
    core::core project_options project_sanitizers GTest::gtest_main)
  target_compile_definitions(test_plugin_multi PRIVATE
    APPFW_FAKE_PLUGIN_DIR="$<TARGET_FILE_DIR:plugin_multi>")
  add_dependencies(test_plugin_multi plugin_multi)
  appfw_gtest(test_plugin_multi integration)
endif()

# V3-6: 真实跨进程 RPC 端到端 —— rpc_probe 在独立 OS 进程起 server，
# test_rpc_e2e 在测试进程做 client，真实通过命名管道 / Unix socket 往返。
if(APPFW_USE_NLOHMANN)
  add_executable(rpc_probe rpc_probe.cpp)
  target_link_libraries(rpc_probe PRIVATE
    foundation::foundation project_options project_sanitizers)

  add_executable(test_rpc_e2e test_rpc_e2e.cpp)
  target_link_libraries(test_rpc_e2e PRIVATE
    foundation::foundation project_options project_sanitizers GTest::gtest_main)
  target_compile_definitions(test_rpc_e2e PRIVATE
    RPC_PROBE_PATH="$<TARGET_FILE:rpc_probe>")
  add_dependencies(test_rpc_e2e rpc_probe)
  appfw_gtest(test_rpc_e2e e2e)
endif()

# V3-9: 控制通道集成测试。ControlServer 是 core 内部组件（core 为隐藏可见性
# 共享库，符号不导出），故测试直接编译 control_server.cpp 源；requestStop 等
# 进程级停止标志由 core.dll 导出，链接 core::core 取得同一标志。
if(APPFW_USE_NLOHMANN)
  add_executable(test_control test_control.cpp ../core/src/control_server.cpp)
  target_include_directories(test_control PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../core/src)
  target_link_libraries(test_control PRIVATE
    core::core foundation::foundation project_options project_sanitizers GTest::gtest_main)
  appfw_gtest(test_control integration)
endif()

# V3-6: 真实 app.exe 子进程端到端 —— 用 runProcess 拉起 app.exe，
# 验证 CLI 分发 / 插件加载 / 退出码 / v1 清单拒绝（清单解析 + 真实插件均需开启）。
if(APPFW_USE_NLOHMANN AND BUILD_PLUGIN_NETWORK)
  add_executable(test_app_e2e test_app_e2e.cpp)
  target_link_libraries(test_app_e2e PRIVATE
    foundation::foundation project_options project_sanitizers GTest::gtest_main)
  target_compile_definitions(test_app_e2e PRIVATE
    APPFW_APP_PATH="$<TARGET_FILE:app>"
    APPFW_PLUGIN_NETWORK_DLL="$<TARGET_FILE:plugin_network>")
  add_dependencies(test_app_e2e app plugin_network)
  appfw_gtest(test_app_e2e e2e)
endif()
