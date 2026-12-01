# Sanitizer 开关 —— 独立构建，不进 Release 产物
# 用法： cmake -B build-asan -DENABLE_ASAN=ON -DCMAKE_BUILD_TYPE=Debug

option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)

add_library(project_sanitizers INTERFACE)

if(ENABLE_ASAN)
  if(MSVC)
    target_compile_options(project_sanitizers INTERFACE /fsanitize=address)
    target_link_options(project_sanitizers INTERFACE /fsanitize=address)
  else()
    target_compile_options(project_sanitizers INTERFACE -fsanitize=address -fno-omit-frame-pointer)
    target_link_options(project_sanitizers INTERFACE -fsanitize=address)
  endif()
  message(STATUS "Sanitizers: ASan ON")
endif()

if(ENABLE_UBSAN AND NOT MSVC)
  target_compile_options(project_sanitizers INTERFACE -fsanitize=undefined -fno-sanitize-recover=all)
  target_link_options(project_sanitizers INTERFACE -fsanitize=undefined)
  message(STATUS "Sanitizers: UBSan ON")
endif()

if(ENABLE_TSAN AND NOT MSVC)
  target_compile_options(project_sanitizers INTERFACE -fsanitize=thread)
  target_link_options(project_sanitizers INTERFACE -fsanitize=thread)
  message(STATUS "Sanitizers: TSan ON")
endif()

# 注意：ASan 与 TSan 不能同时开启
if(ENABLE_ASAN AND ENABLE_TSAN)
  message(FATAL_ERROR "ASan and TSan cannot be enabled at the same time")
endif()
