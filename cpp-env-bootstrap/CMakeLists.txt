cmake_minimum_required(VERSION 3.20)
project(CppBootstrap VERSION 0.1.0 LANGUAGES CXX)

# FetchContent 解压使用提取时刻时间戳，避免归档旧时间戳导致增量构建漏编第三方头文件。
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

# ========== 全局 C++ 标准 ==========
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ========== 加载外层设施模块 ==========
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerOptions)
include(Sanitizers)
include(Plugin)

# ========== 统一输出目录 ==========
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ========== 注入版本信息（供 core 使用） ==========
execute_process(
  COMMAND git rev-parse --short HEAD
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  OUTPUT_VARIABLE GIT_COMMIT_HASH
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)
if(NOT GIT_COMMIT_HASH)
  set(GIT_COMMIT_HASH "unknown")
endif()
add_compile_definitions(
  APP_VERSION="${PROJECT_VERSION}"
  GIT_COMMIT_HASH="${GIT_COMMIT_HASH}"
)
message(STATUS "Building ${PROJECT_NAME} v${PROJECT_VERSION} (${GIT_COMMIT_HASH})")

# ========== 基础库第三方依赖开关（第三方仅 foundation 内部使用） ==========
option(APPFW_USE_NLOHMANN "Use nlohmann/json inside foundation (appfw::json)" ON)
option(APPFW_USE_IXWEBSOCKET "Use ixwebsocket inside foundation (websocket server)" ON)
option(APPFW_USE_CPPHTTPLIB "Use cpp-httplib inside foundation (HTTP client/server)" ON)
option(APPFW_USE_FMT "Use fmt as backend for appfw::format" OFF)
option(APPFW_USE_ZLIB "Use zlib inside foundation (gzip)" ON)
option(APPFW_USE_MINIZ "Use miniz inside foundation (zip archives)" ON)
option(APPFW_USE_SQLITE "Use SQLite inside foundation (KV store backend)" ON)
option(APPFW_USE_MBEDTLS "Use mbedTLS inside foundation (crypto + HTTPS/TLS)" ON)

# ========== foundation 基础库（独立层，非插件） ==========
add_subdirectory(foundation)

# ========== core 库 ==========
add_library(core SHARED
  core/src/application.cpp
  core/src/cli.cpp
  core/src/control_server.cpp
  core/src/plugin_loader.cpp
  core/src/stop_token.cpp
)
add_library(core::core ALIAS core)
target_include_directories(core
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/core/internal
)
target_compile_definitions(core PRIVATE CORE_BUILDING)
target_link_libraries(core
  PUBLIC project_options foundation::foundation
  PRIVATE
    $<$<PLATFORM_ID:Linux>:-ldl>   # POSIX dlopen
)

# ========== 插件 ==========
# 所有插件必须 #include <foundation/plugin_export.h> + PLUGIN_REGISTER(...)
# 宏展开为 extern "C" void appfw_plugin_entry() —— 跨 DLL 边界统一锚点，
# PluginLoader 运行时显式 dlsym + 调用，entry 内部完成自注册。
# DLL 输出到 bin/plugins/，PluginLoader 扫描加载，不再编译期链接。

option(BUILD_PLUGIN_NETWORK "Build the network demo plugin" ON)
if(BUILD_PLUGIN_NETWORK)
  add_subdirectory(plugins/network)
endif()

# 后续新增插件在此追加，例如：
# option(BUILD_PLUGIN_UI "Build the ui plugin" OFF)
# if(BUILD_PLUGIN_UI)
#   add_subdirectory(plugins/ui)
# endif()

# ========== 可执行文件 ==========
# 编译时不链接插件 DLL——全部靠 PluginLoader 运行时扫描 plugins/ 子目录
add_executable(app core/src/main.cpp)
target_link_libraries(app PRIVATE core::core)
# 把插件真实输出目录作为默认 plugin.dir 注入 core（application.cpp 在 core 里编译），
# 避免 VS 多配置下 app.exe 在 bin/<Config>/ 而插件在 bin/plugins/ 导致相对路径找不到插件。
if(BUILD_PLUGIN_NETWORK)
  target_compile_definitions(core PRIVATE
    APPFW_DEFAULT_PLUGIN_DIR="$<TARGET_FILE_DIR:plugin_network>")
endif()

# ========== 测试 ==========
option(BUILD_TESTING "Build the testing tree" ON)
option(BUILD_BENCHMARK "Build benchmark executables" OFF)

if(BUILD_TESTING OR BUILD_BENCHMARK)
  enable_testing()
endif()

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

if(BUILD_BENCHMARK)
  add_subdirectory(bench)
endif()
