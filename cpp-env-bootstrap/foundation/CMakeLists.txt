# foundation：独立基础库（DLL），不是插件
# core 和所有插件都链接它，全局状态唯一

add_library(foundation SHARED
  src/log.cpp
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
