#pragma once
#include <foundation/foundation_api.h>
#include <memory>

// ========== 插件统一注册入口 ==========
//
// 架构：
//   插件 DLL 被 PluginLoader 加载后，Loader 显式调用 DLL 导出的
//   appfw_plugin_entry 函数。插件在这个函数体里调
//   PluginRegistry::instance().registerFactory() 完成自注册。
//
//   为什么不用 .init section 自动触发：
//     C++ DLL 的静态变量初始化（__do_global_ctors）发生在 DllMain
//     DLL_PROCESS_ATTACH 时。MinGW 下 SHARED DLL 的 .init 执行顺序
//     可能依赖 Windows Loader 的依赖拓扑排序——但如果 entry 函数
//     里调了其他 DLL 的 API（PluginRegistry 在 foundation.dll），就会有
//     初始化顺序依赖问题。把注册移到 Loader 显式调用时做，
//     Loader 可以先确保所有依赖 DLL （foundation.dll）已经加载并初始化完毕，
//     再调 entry → 零风险。
//
//   跨 DLL 边界必须 extern "C"，禁止 name mangling。
//   所有插件导出同名函数，与插件无关——PluginLoader 统一 dlsym。
//
// 用法（插件 .cpp 里）：
//   #include <foundation/plugin_export.h>
//   PLUGIN_REGISTER(NetworkPlugin, "network", "1.0.0")

#if defined(_WIN32) || defined(__CYGWIN__)
  #define PLUGIN_ENTRY_API __declspec(dllexport)
#else
  #define PLUGIN_ENTRY_API __attribute__((visibility("default")))
#endif

#define PLUGIN_REGISTER(ClassName, NameStr, VersionStr) \
  extern "C" PLUGIN_ENTRY_API void appfw_plugin_entry() { \
    appfw::PluginRegistry::instance().registerFactory( \
      NameStr, VersionStr, \
      []() -> std::unique_ptr<appfw::IPlugin> { return std::make_unique<ClassName>(); }); \
  }
