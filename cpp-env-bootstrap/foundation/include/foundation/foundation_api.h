#pragma once

// foundation 基础库导出宏：独立 DLL，core / 插件 / 测试都链接它。
// 宏名 APPFW_API / APPFW_BUILDING 与统一顶层命名空间 appfw 对齐。
#ifdef _WIN32
  #ifdef APPFW_BUILDING
    #define APPFW_API __declspec(dllexport)
  #else
    #define APPFW_API __declspec(dllimport)
  #endif
#else
  #define APPFW_API __attribute__((visibility("default")))
#endif
