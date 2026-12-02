# foundation：独立基础库（DLL），不是插件
# 定义 ILogger/IConfig 接口和默认实现；实例由 Composition Root 注入

add_library(foundation SHARED
  src/log.cpp
  src/log_scope.cpp
  src/config.cpp
  src/event_bus.cpp
  src/plugin_manager.cpp
  src/id.cpp
  src/time_utils.cpp
  src/thread_pool.cpp
  src/file_utils.cpp
  src/line_index.cpp
  src/json.cpp
  src/json_rpc.cpp
  src/websocket.cpp
)
add_library(foundation::foundation ALIAS foundation)

target_compile_definitions(foundation PRIVATE APPFW_BUILDING)
target_include_directories(foundation
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(foundation PUBLIC project_options project_sanitizers)

# ===== JSON：nlohmann 仅 foundation 内部使用，SYSTEM 包含隔离其警告 =====
if(APPFW_USE_NLOHMANN)
  include(FetchContent)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  )
  FetchContent_GetProperties(nlohmann_json)
  if(NOT nlohmann_json_POPULATED)
    FetchContent_Populate(nlohmann_json)
  endif()
  # 只取头文件目录（不 add_subdirectory 其工程），SYSTEM 使 -Werror 不波及第三方头。
  target_include_directories(foundation SYSTEM PUBLIC ${nlohmann_json_SOURCE_DIR}/include)
  target_compile_definitions(foundation PUBLIC APPFW_HAS_NLOHMANN)
endif()

# ===== WebSocket：ixwebsocket 仅 foundation 内部使用（PRIVATE，不泄漏到产品） =====
if(APPFW_USE_IXWEBSOCKET)
  set(USE_TLS OFF CACHE BOOL "" FORCE)   # 仅 ws://，不引入 OpenSSL
  set(USE_ZLIB OFF CACHE BOOL "" FORCE)  # 关闭压缩，不引入 zlib
  set(BUILD_DEMO OFF CACHE BOOL "" FORCE)
  set(BUILD_TEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(ixwebsocket
    URL https://github.com/machinezone/IXWebSocket/archive/refs/tags/v11.4.5.zip
  )
  FetchContent_MakeAvailable(ixwebsocket)
  target_link_libraries(foundation PRIVATE ixwebsocket)
  # ix 头以 SYSTEM 包含，避免第三方头警告触发 -Werror。
  target_include_directories(foundation SYSTEM PRIVATE ${ixwebsocket_SOURCE_DIR})
  target_compile_definitions(foundation PUBLIC APPFW_HAS_IXWEBSOCKET)
endif()
