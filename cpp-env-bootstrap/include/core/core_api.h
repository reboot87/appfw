#pragma once

// 导出宏：Windows 上导出符号，其他平台用 visibility
#ifdef _WIN32
  #ifdef CORE_BUILDING
    #define CORE_API __declspec(dllexport)
  #else
    #define CORE_API __declspec(dllimport)
  #endif
#else
  #define CORE_API __attribute__((visibility("default")))
#endif

namespace appfw {

// 版本信息（定义在 application.cpp，值来自 CMake 编译定义）
CORE_API const char* appVersion();
CORE_API const char* gitCommitHash();

} // namespace appfw
