# 测试框架：优先用 FetchContent 拉 GTest，也可用 vcpkg/系统包
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)  # Windows CRT 一致
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

add_executable(test_core test_service_registry.cpp test_event_bus.cpp)
target_link_libraries(test_core PRIVATE
  core::core project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_core)

add_executable(test_foundation test_foundation.cpp)
target_link_libraries(test_foundation PRIVATE
  foundation::foundation project_options project_sanitizers GTest::gtest_main)
gtest_discover_tests(test_foundation)

if(BUILD_PLUGIN_NETWORK)
  add_plugin_test(network lifecycle test_network_lifecycle.cpp)
endif()
