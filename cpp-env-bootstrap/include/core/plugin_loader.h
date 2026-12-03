#pragma once
#include <core/core_api.h>
#include <foundation/log.h>
#include <string>
#include <vector>
#include <memory>
#include <mutex>

namespace appfw {

// 插件加载器：运行时扫描目录 + LoadLibrary/dlopen + 显式调用入口函数
//
// 架构：
//   PluginLoader 扫描 *_plugin.dll / .so / .dylib，LoadLibrary 后
//   显式 dlsym("appfw_plugin_entry") 并调用。插件 entry 内部调
//   PluginRegistry::registerFactory() 完成自注册。
//
//   为什么用显式调用而不是 .init section：
//     C++ DLL 静态初始化顺序可能导致 PluginRegistry 还没就绪。
//     显式调用时机确定——Loader 此时 core.dll 已加载完毕。
//
//   生命周期安全：
//     PluginLoader 析构时先 removeFactories(自己加载的插件名)
//     → 析构 std::function（此时 DLL 还在内存），再 FreeLibrary。
//     绝对不能反过来（已验证 → SIGSEGV）。

struct LoadResult {
  bool success = false;
  std::string dll_path;
  std::string dll_name;    // 不含路径的文件名
  std::vector<std::string> plugin_names;  // 此 DLL 注册的全部插件名（可能多个）
  std::string error;
};

class CORE_API PluginLoader {
public:
  explicit PluginLoader(appfw::ILogger& logger);
  ~PluginLoader();

  std::vector<LoadResult> loadFromDirectory(const std::string& directory);
  LoadResult loadOne(const std::string& dll_path);
  std::vector<std::string> loadedPaths() const;

  // 插件 DLL 文件名后缀（平台相关：_plugin.dll / _plugin.so / _plugin.dylib）。
  // 供应用层扫描目录时匹配，避免后缀逻辑在多处重复。
  static std::string pluginSuffix();

private:
  appfw::ILogger& logger_;

  std::vector<void*> handles_;                 // 已成功加载的 DLL 句柄（跨平台 void*）
  std::vector<std::string> paths_;             // DLL 路径（与 handles_ 一一对齐）
  std::vector<std::vector<std::string>> my_plugins_;  // 每个 DLL 注册的插件名（与 handles_ 一一对齐）
  // 三个数组只在"entry 成功"后同时 push，失败路径不入表，保证索引对齐。
  mutable std::mutex mutex_;
};

} // namespace appfw
