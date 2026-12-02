#pragma once
#include <core/core_api.h>
#include <core/service_registry.h>
#include <foundation/log.h>
#include <foundation/config.h>
#include <string>
#include <vector>
#include <memory>
#include <functional>

namespace core {

struct PluginInfo {
  std::string name;
  std::string version;
  std::vector<std::string> dependencies;
};

// 插件上下文：注入的依赖都在这里，显式传递，不查找
struct PluginContext {
  ServiceRegistry& services;
  foundation::ILogger& logger;
  foundation::IConfig& config;
};

class CORE_API IPlugin {
public:
  virtual ~IPlugin() = default;
  virtual const PluginInfo& info() const = 0;
  virtual bool initialize(const PluginContext& ctx) = 0;
  virtual void shutdown() = 0;
};

using PluginFactory = std::function<std::unique_ptr<IPlugin>()>;

// 全局插件注册表（单例）
class CORE_API PluginRegistry {
public:
  static PluginRegistry& instance();
  ~PluginRegistry();   // 显式声明，.cpp 里定义（Impl 是不完整类型，必须在 .cpp 里析构）
  void registerFactory(const std::string& name, const std::string& version, PluginFactory factory);
  std::unique_ptr<IPlugin> create(const std::string& name) const;
  std::vector<std::string> names() const;
  void setCurrentPlugin(const std::string& name);
  std::string currentPlugin() const;

  // 从注册表中删除指定插件名（卸载 DLL 前必须先调，析构 std::function
  // 须在 DLL 还在内存时完成——否则 SIGSEGV，已验证的根因）。
  void removeFactories(const std::vector<std::string>& names);

  // 清空全部（不推荐，仅用于进程退出阶段或测试）
  void clearAllFactories();

  // ===== 给 PluginLoader 用的 modify-tracking =====
  //
  // 问题背景：之前用 std::set_difference(before, after) 找 entry 期间
  // 新注册的 key。但如果 entry 覆盖了已有的同名插件（另一个 DLL 注册的），
  // set_difference 不会把这个 key 算进去（before 和 after 里都有）→
  // PluginLoader 的 my_plugins_ 漏记 → 析构时不 removeFactories →
  // FreeLibrary 后 Registry 里留下悬空 factory → SIGSEGV。
  //
  // 修法：registerFactory 每次都记录被修改（新增或覆盖）的 key，
  // loadOne 在 entry 调用前 clearModified()，调用后 consumeModified()
  // → 拿到完整 key 列表，包括被覆盖的。
  void clearModified();
  std::vector<std::string> consumeModified();

private:
  PluginRegistry();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace core
