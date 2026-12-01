#pragma once

// foundation 基础库导出宏：独立 DLL，core 和所有插件都链接它
#ifdef _WIN32
  #ifdef FOUNDATION_BUILDING
    #define FOUNDATION_API __declspec(dllexport)
  #else
    #define FOUNDATION_API __declspec(dllimport)
  #endif
#else
  #define FOUNDATION_API __attribute__((visibility("default")))
#endif
