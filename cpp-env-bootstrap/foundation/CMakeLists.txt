# foundation：独立基础库（DLL），不是插件
# 定义 ILogger/IConfig 接口和默认实现；实例由 Composition Root 注入

add_library(foundation SHARED
  src/log.cpp
  src/log_scope.cpp
  src/config.cpp
)
add_library(foundation::foundation ALIAS foundation)

target_compile_definitions(foundation PRIVATE FOUNDATION_BUILDING)
target_include_directories(foundation
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(foundation PUBLIC project_options project_sanitizers)
