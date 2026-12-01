#include <core/core_api.h>
#include <core/plugin.h>
#include <core/service_registry.h>
#include <core/event_bus.h>
#include <foundation/log.h>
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

// ---- Application：加载并运行所有已注册插件 ----
class Application {
public:
  int run() {
    LOG_INFO(std::string("App v") + appVersion() + " (" + gitCommitHash() + ")");

    ServiceRegistry registry;
    EventBus bus;
    registry.registerService<EventBus>("core.event_bus", std::make_unique<EventBus>());

    auto names = PluginRegistry::instance().names();
    LOG_INFO("Registered plugins: " + std::to_string(names.size()));

    // 日志是 foundation 基础库，永远可用——不需要两阶段加载、不需要注入
    for (const auto& name : names) {
      foundation::log::setContext(name);   // 日志/崩溃上下文
      auto plugin = PluginRegistry::instance().create(name);
      if (!plugin) continue;
      if (plugin->initialize(registry)) {
        LOG_INFO("plugin loaded: " + plugin->info().name +
                 " v" + plugin->info().version);
        plugins_.push_back(std::move(plugin));
      } else {
        LOG_ERROR("plugin initialize failed: " + name);
      }
    }
    foundation::log::clearContext();

    bus.publish("app.ready", "started");

    for (auto& plugin : plugins_) plugin->shutdown();
    return 0;
  }

private:
  std::vector<std::unique_ptr<IPlugin>> plugins_;
};

} // namespace core

int runApplication() { return core::Application().run(); }
