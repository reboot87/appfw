#include <core/plugin.h>
#include <core/event_bus.h>
#include <foundation/log.h>
#include <string>

// 示例插件：演示自注册 + 服务获取 + 直接用 foundation 日志（非插件服务）
class NetworkPlugin final : public core::IPlugin {
public:
  const core::PluginInfo& info() const override { return info_; }

  bool initialize(core::ServiceRegistry& registry) override {
    // 日志是编译期依赖，直接用，不经服务注册表
    LOG_INFO("network plugin initializing");

    auto* bus = registry.acquire<core::EventBus>("core.event_bus");
    if (!bus) {
      LOG_ERROR("core.event_bus not available");
      return false;  // 依赖缺失时返回 false，不崩溃
    }
    bus->subscribe("app.ready", [](const std::string& payload) {
      (void)payload;
      // 实际项目中这里启动网络服务
    });
    return true;
  }

  void shutdown() override {
    // 释放资源、取消订阅、停线程
  }

private:
  core::PluginInfo info_{"network", "1.0.0", {}};
};

CORE_REGISTER_PLUGIN(NetworkPlugin, "network", "1.0.0")
