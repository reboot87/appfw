#include <foundation/plugin.h>
#include <foundation/event_bus.h>
#include <foundation/plugin_export.h>
#include <foundation/log.h>
#include <foundation/log_scope.h>
#include <memory>
#include <string>
// 边界处仍然显式注入；内部辅助函数通过作用域 logger 写日志，不再层层传参。
class NetworkPlugin final : public appfw::IPlugin {
public:
  const appfw::PluginInfo& info() const override { return info_; }

  bool initialize(const appfw::PluginContext& ctx) override {
    // 从注入的根 logger 派生带插件上下文的 logger，并持有它。
    logger_ = ctx.logger.withContext(info_.name);

    // 设置插件作用域：下面的 initialize 代码和被调用的辅助函数
    // 都可以直接用 logInfo()/logError()，无需再传 logger 参数。
    appfw::ScopedLogger scope(*logger_);
    appfw::logInfo("network plugin initializing");

    if (!subscribeToReady(ctx.services)) {
      return false;  // 依赖缺失时返回 false，不崩溃
    }
    return true;
  }

  void shutdown() override {
    // 必须显式退订：EventBus 里存着指向本插件 DLL 代码的 std::function。
    // 若不退订，一旦插件先于 EventBus 卸载，析构/调用就会跳进已卸载内存。
    if (bus_ && sub_id_ != 0) {
      bus_->unsubscribe(kReadyTopic, sub_id_);
      sub_id_ = 0;
    }
    bus_.reset();

    if (logger_) {
      appfw::ScopedLogger scope(*logger_);
      appfw::logInfo("network plugin shutting down");
    }
  }

private:
  static constexpr const char* kReadyTopic = "app.ready";

  // 注意：这里没有 logger 参数。日志来自 initialize() 设置的作用域。
  bool subscribeToReady(appfw::ServiceRegistry& services) {
    // 用 acquireShared 持有 EventBus：即使注册表之后释放了该服务，
    // 本插件手里的 bus_ 仍保证对象存活，退订时不会悬空。
    bus_ = services.getServiceShared<appfw::EventBus>();
    if (!bus_) {
      appfw::logError("event_bus not available");
      return false;
    }

    std::weak_ptr<appfw::ILogger> weakLog = logger_;
    sub_id_ = bus_->subscribe(kReadyTopic, [weakLog](const std::string& payload) {
      (void)payload;
      if (auto log = weakLog.lock()) {
        log->info("network received app.ready");
      }
    });
    return true;
  }

  appfw::PluginInfo info_{"network", "1.0.0", {}};
  std::shared_ptr<appfw::ILogger> logger_;
  std::shared_ptr<appfw::EventBus> bus_;
  appfw::EventBus::SubscriptionId sub_id_ = 0;
};

// 自动生成插件入口 appfw_plugin_entry，LoadLibrary 后被显式调用 → 注册工厂
PLUGIN_REGISTER(NetworkPlugin, "network", "1.0.0")
