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

// 全局插件注册表（单例，静态自注册机制使用）
class CORE_API PluginRegistry {
public:
  static PluginRegistry& instance();
  void registerFactory(const std::string& name, const std::string& version, PluginFactory factory);
  std::unique_ptr<IPlugin> create(const std::string& name) const;
  std::vector<std::string> names() const;
  void setCurrentPlugin(const std::string& name);   // 供崩溃定位使用
  std::string currentPlugin() const;

private:
  PluginRegistry();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace core

// 静态自注册宏：插件 .cpp 里一行完成注册
// 利用同一构建、同一编译器的特性
#define CORE_REGISTER_PLUGIN(ClassName, Name, Version)                       \
  namespace {                                                                \
  const bool ClassName##_registered = [] {                                   \
    core::PluginRegistry::instance().registerFactory(                        \
      Name, Version, []() -> std::unique_ptr<core::IPlugin> {                 \
        return std::make_unique<ClassName>();                                 \
      });                                                                    \
    return true;                                                              \
  }();                                                                        \
  }
