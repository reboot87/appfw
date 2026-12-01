#include <core/plugin.h>
#include <core/event_bus.h>
#include <foundation/log.h>
#include <memory>
#include <string>

// 示例插件：演示自注册 + 通过 PluginContext 接收注入依赖。
// 插件不查找日志、不创建日志实现，只用 ILogger 接口。
class NetworkPlugin final : public core::IPlugin {
public:
  const core::PluginInfo& info() const override { return info_; }

  bool initialize(const core::PluginContext& ctx) override {
    // 从注入的根 logger 派生带插件上下文的 logger，并持有它，
    // 这样 initialize 之外的回调/关闭阶段也能安全使用。
    logger_ = ctx.logger.withContext(info_.name);
    logger_->info("network plugin initializing");

    auto* bus = ctx.services.acquire<core::EventBus>("core.event_bus");
    if (!bus) {
      logger_->error("core.event_bus not available");
      return false;  // 依赖缺失时返回 false，不崩溃
    }

    std::weak_ptr<foundation::ILogger> weakLog = logger_;
    bus->subscribe("app.ready", [weakLog](const std::string& payload) {
      (void)payload;
      if (auto log = weakLog.lock()) {
        log->info("network received app.ready");
      }
    });
    return true;
  }

  void shutdown() override {
    if (logger_) {
      logger_->info("network plugin shutting down");
    }
    // 实际项目中这里还要取消订阅、停线程、释放连接。
  }

private:
  core::PluginInfo info_{"network", "1.0.0", {}};
  std::shared_ptr<foundation::ILogger> logger_;
};

CORE_REGISTER_PLUGIN(NetworkPlugin, "network", "1.0.0")
