#include <core/plugin.h>
#include <core/event_bus.h>
#include <core/plugin_export.h>
#include <foundation/log.h>
#include <foundation/log_scope.h>
#include <memory>
#include <string>
// 边界处仍然显式注入；内部辅助函数通过作用域 logger 写日志，不再层层传参。
class NetworkPlugin final : public core::IPlugin {
public:
  const core::PluginInfo& info() const override { return info_; }

  bool initialize(const core::PluginContext& ctx) override {
    // 从注入的根 logger 派生带插件上下文的 logger，并持有它。
    logger_ = ctx.logger.withContext(info_.name);

    // 设置插件作用域：下面的 initialize 代码和被调用的辅助函数
    // 都可以直接用 logInfo()/logError()，无需再传 logger 参数。
    foundation::ScopedLogger scope(*logger_);
    foundation::logInfo("network plugin initializing");

    if (!subscribeToReady(ctx.services)) {
      return false;  // 依赖缺失时返回 false，不崩溃
    }
    return true;
  }

  void shutdown() override {
    if (logger_) {
      foundation::ScopedLogger scope(*logger_);
      foundation::logInfo("network plugin shutting down");
    }
    // 实际项目中这里还要取消订阅、停线程、释放连接。
  }

private:
  // 注意：这里没有 logger 参数。日志来自 initialize() 设置的作用域。
  bool subscribeToReady(core::ServiceRegistry& services) {
    auto* bus = services.acquire<core::EventBus>("core.event_bus");
    if (!bus) {
      foundation::logError("core.event_bus not available");
      return false;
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

  core::PluginInfo info_{"network", "1.0.0", {}};
  std::shared_ptr<foundation::ILogger> logger_;
};

// 自动生成插件入口 appfw_plugin_entry，LoadLibrary 后被显式调用 → 注册工厂
PLUGIN_REGISTER(NetworkPlugin, "network", "1.0.0")
