#include <core/plugin.h>
#include <core/event_bus.h>
#include <string>

// 示例插件：演示自注册 + 服务获取 + 事件订阅
class NetworkPlugin final : public core::IPlugin {
public:
  const core::PluginInfo& info() const override { return info_; }

  bool initialize(core::ServiceRegistry& registry) override {
    auto* bus = registry.acquire<core::EventBus>("core.event_bus");
    if (!bus) return false;  // 依赖缺失时返回 false，不崩溃
    bus->subscribe("app.ready", [](const std::string& payload) {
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
