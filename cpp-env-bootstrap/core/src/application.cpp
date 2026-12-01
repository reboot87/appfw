#include <core/application.h>
#include <core/core_api.h>
#include <core/plugin.h>
#include <core/service_registry.h>
#include <core/event_bus.h>
#include <foundation/log.h>
#include <foundation/config.h>
#include <vector>
#include <unordered_map>

namespace core {

const char* appVersion() { return APP_VERSION; }
const char* gitCommitHash() { return GIT_COMMIT_HASH; }

struct EventBus::Impl {
  std::unordered_map<std::string, std::vector<Handler>> handlers;
};

void EventBus::subscribe(const std::string& topic, Handler handler) {
  if (!impl_) impl_ = std::make_unique<Impl>();
  impl_->handlers[topic].push_back(std::move(handler));
}
void EventBus::publish(const std::string& topic, const std::string& payload) {
  if (!impl_) return;
  auto it = impl_->handlers.find(topic);
  if (it == impl_->handlers.end()) return;
  for (auto& h : it->second) h(payload);
}
void EventBus::clear(const std::string& topic) {
  if (impl_) impl_->handlers.erase(topic);
}

// ---- Application：依赖通过构造注入 ----
class Application {
public:
  Application(foundation::ILogger& logger, foundation::IConfig& config)
    : logger_(logger), config_(config) {}

  int run() {
    logger_.info(std::string("App v") + appVersion() + " (" + gitCommitHash() + ")");

    ServiceRegistry registry;
    registerBuiltinServices(registry);

    auto names = PluginRegistry::instance().names();
    logger_.info("Registered plugins: " + std::to_string(names.size()));

    for (const auto& name : names) {
      PluginRegistry::instance().setCurrentPlugin(name);   // 崩溃定位上下文
      auto plugin = PluginRegistry::instance().create(name);
      if (!plugin) continue;

      // core 自己记录一条带插件上下文的日志；插件拿到的是根 logger，
      // 由插件在自己的 initialize 中用 withContext 创建并持有自己的 logger。
      auto pluginLog = logger_.withContext(name);
      PluginContext pluginCtx{registry, logger_, config_};

      if (plugin->initialize(pluginCtx)) {
        pluginLog->info("plugin loaded v" + plugin->info().version);
        plugins_.push_back(std::move(plugin));
      } else {
        pluginLog->error("plugin initialize failed");
      }
    }
    PluginRegistry::instance().setCurrentPlugin("");

    // 发一个启动完成事件
    if (auto* bus = registry.acquire<EventBus>("core.event_bus"))
      bus->publish("app.ready", "started");

    for (auto& plugin : plugins_) plugin->shutdown();
    return 0;
  }

private:
  void registerBuiltinServices(ServiceRegistry& registry) {
    // core 自带的服务（事件总线）——日志/配置不在这里，它们是注入的
    registry.registerService<EventBus>("core.event_bus", std::make_unique<EventBus>());
  }

  foundation::ILogger& logger_;
  foundation::IConfig& config_;
  std::vector<std::unique_ptr<IPlugin>> plugins_;
};

int runApplication(foundation::ILogger& logger, foundation::IConfig& config) {
  return Application(logger, config).run();
}

} // namespace core
