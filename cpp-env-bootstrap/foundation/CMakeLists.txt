# foundation：独立基础库（DLL），不是插件
# 定义 ILogger/IConfig 接口和默认实现；实例由 Composition Root 注入

add_library(foundation SHARED
  src/log.cpp
  src/log_scope.cpp
  src/config.cpp
  src/event_bus.cpp
  src/plugin_manager.cpp
  src/plugin_manifest.cpp
  src/id.cpp
  src/time_utils.cpp
  src/thread_pool.cpp
  src/file_utils.cpp
  src/file_watcher.cpp
  src/process.cpp
  src/line_index.cpp
  src/json.cpp
  src/json_rpc.cpp
  src/websocket.cpp
  src/http.cpp
  src/http_server.cpp
  src/http_file.cpp
  src/compression.cpp
  src/kv_store.cpp
  src/sqlite_kv_store.cpp
  src/sqlite_database.cpp
  src/sqlite_migration.cpp
  src/crash_handler.cpp
  src/ai.cpp
  src/crypto.cpp
  src/key_vault.cpp
  src/rpc_framing.cpp
  src/rpc_transport_win.cpp
  src/rpc_transport_posix.cpp
  src/rpc_bus_bridge.cpp
)
add_library(foundation::foundation ALIAS foundation)

target_compile_definitions(foundation PRIVATE APPFW_BUILDING)
target_include_directories(foundation
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(foundation PUBLIC project_options project_sanitizers)
# 崩溃捕获：Windows 用系统 DbgHelp 写 minidump（不引入第三方崩溃库）。
target_link_libraries(foundation PRIVATE $<$<PLATFORM_ID:Windows>:dbghelp>)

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

# ===== 加密 / TLS：mbedTLS 仅 foundation 内部使用，提供加密原语并给 httplib 提供 TLS =====
if(APPFW_USE_MBEDTLS)
  include(FetchContent)
  set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
  set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(mbedtls
    URL https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/mbedtls-3.5.2.zip
  )
  FetchContent_MakeAvailable(mbedtls)
  target_link_libraries(foundation PRIVATE mbedtls)
  target_compile_definitions(foundation PUBLIC APPFW_HAS_MBEDTLS APPFW_HAS_TLS)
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

# ===== HTTP：固定 release，仅 foundation 私有头文件模式使用 =====
if(APPFW_USE_CPPHTTPLIB)
  include(FetchContent)
  FetchContent_Declare(cpp_httplib
    URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.32.0.zip
  )
  FetchContent_GetProperties(cpp_httplib)
  if(NOT cpp_httplib_POPULATED)
    FetchContent_Populate(cpp_httplib)
  endif()
  # 不 add_subdirectory，不继承项目警告；可选依赖均关闭。
  target_include_directories(foundation SYSTEM PRIVATE ${cpp_httplib_SOURCE_DIR})
  target_compile_definitions(foundation PUBLIC APPFW_HAS_HTTP)
  if(APPFW_USE_MBEDTLS)
    # 让 httplib 用 mbedTLS 实现 https：宏必须在包含 httplib.h 前定义（PRIVATE 对 foundation 自身源码生效）。
    # 注意：APPFW_HAS_TLS 是编译期定义而非 CMake 变量，这里用选项变量 APPFW_USE_MBEDTLS 作条件。
    target_compile_definitions(foundation PRIVATE CPPHTTPLIB_MBEDTLS_SUPPORT)
    # httplib 的 mbedTLS 后端在 Windows 上通过系统证书库（crypt32）加载/校验 CA。
    target_link_libraries(foundation PRIVATE $<$<PLATFORM_ID:Windows>:crypt32>)
  endif()
  # httplib v0.32+ 要求 Windows 10+（_WIN32_WINNT >= 0x0A00），否则编译期 #error。
  target_compile_definitions(foundation PRIVATE
    $<$<PLATFORM_ID:Windows>:_WIN32_WINNT=0x0A00>
    $<$<PLATFORM_ID:Windows>:WINVER=0x0A00>)
  target_link_libraries(foundation PRIVATE $<$<PLATFORM_ID:Windows>:ws2_32>)
endif()

# ===== 压缩 / KV：第三方 C 源码编译到独立 target，SYSTEM 包含且不继承项目警告 =====
if(APPFW_USE_ZLIB OR APPFW_USE_MINIZ OR APPFW_USE_SQLITE)
  enable_language(C)
endif()

if(APPFW_USE_ZLIB)
  include(FetchContent)
  FetchContent_Declare(appfw_zlib_src
    URL https://github.com/madler/zlib/archive/refs/tags/v1.3.1.zip
  )
  FetchContent_GetProperties(appfw_zlib_src)
  if(NOT appfw_zlib_src_POPULATED)
    FetchContent_Populate(appfw_zlib_src)
  endif()
  add_library(appfw_zlib STATIC
    ${appfw_zlib_src_SOURCE_DIR}/adler32.c
    ${appfw_zlib_src_SOURCE_DIR}/compress.c
    ${appfw_zlib_src_SOURCE_DIR}/crc32.c
    ${appfw_zlib_src_SOURCE_DIR}/deflate.c
    ${appfw_zlib_src_SOURCE_DIR}/gzclose.c
    ${appfw_zlib_src_SOURCE_DIR}/gzlib.c
    ${appfw_zlib_src_SOURCE_DIR}/gzread.c
    ${appfw_zlib_src_SOURCE_DIR}/gzwrite.c
    ${appfw_zlib_src_SOURCE_DIR}/infback.c
    ${appfw_zlib_src_SOURCE_DIR}/inffast.c
    ${appfw_zlib_src_SOURCE_DIR}/inflate.c
    ${appfw_zlib_src_SOURCE_DIR}/inftrees.c
    ${appfw_zlib_src_SOURCE_DIR}/trees.c
    ${appfw_zlib_src_SOURCE_DIR}/uncompr.c
    ${appfw_zlib_src_SOURCE_DIR}/zutil.c
  )
  target_include_directories(appfw_zlib SYSTEM PUBLIC ${appfw_zlib_src_SOURCE_DIR})
  target_link_libraries(foundation PRIVATE appfw_zlib)
  target_compile_definitions(foundation PUBLIC APPFW_HAS_ZLIB)
endif()

if(APPFW_USE_MINIZ)
  include(FetchContent)
  FetchContent_Declare(appfw_miniz_src
    URL https://github.com/richgel999/miniz/releases/download/3.0.2/miniz-3.0.2.zip
  )
  FetchContent_GetProperties(appfw_miniz_src)
  if(NOT appfw_miniz_src_POPULATED)
    FetchContent_Populate(appfw_miniz_src)
  endif()
  add_library(appfw_miniz STATIC ${appfw_miniz_src_SOURCE_DIR}/miniz.c)
  target_include_directories(appfw_miniz SYSTEM PUBLIC ${appfw_miniz_src_SOURCE_DIR})
  # 关闭 zlib 兼容宏名，避免与 zlib 头在同一编译单元里冲突。
  target_compile_definitions(appfw_miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
  target_link_libraries(foundation PRIVATE appfw_miniz)
  target_compile_definitions(foundation PUBLIC APPFW_HAS_MINIZ)
endif()

if(APPFW_USE_SQLITE)
  include(FetchContent)
  FetchContent_Declare(appfw_sqlite_src
    URL https://www.sqlite.org/2024/sqlite-amalgamation-3450100.zip
  )
  FetchContent_GetProperties(appfw_sqlite_src)
  if(NOT appfw_sqlite_src_POPULATED)
    FetchContent_Populate(appfw_sqlite_src)
  endif()
  add_library(appfw_sqlite3 STATIC ${appfw_sqlite_src_SOURCE_DIR}/sqlite3.c)
  target_include_directories(appfw_sqlite3 SYSTEM PUBLIC ${appfw_sqlite_src_SOURCE_DIR})
  target_compile_definitions(appfw_sqlite3 PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_DEFAULT_MEMSTATUS=0
  )
  target_link_libraries(foundation PRIVATE appfw_sqlite3)
  target_compile_definitions(foundation PUBLIC APPFW_HAS_SQLITE)
endif()
