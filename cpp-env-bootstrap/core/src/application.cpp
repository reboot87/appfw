#include <core/core_api.h>
#include <core/plugin.h>
#include <core/service_registry.h>
#include <core/event_bus.h>
#include <iostream>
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
    std::cout << "App v" << appVersion() << " (" << gitCommitHash() << ")\n";
    ServiceRegistry registry;
    EventBus bus;
    registry.registerService<EventBus>("core.event_bus", std::make_unique<EventBus>());

    auto names = PluginRegistry::instance().names();
    std::cout << "Registered plugins: " << names.size() << "\n";

    std::vector<std::unique_ptr<IPlugin>> plugins;
    for (const auto& name : names) {
      PluginRegistry::instance().setCurrentPlugin(name);  // 崩溃定位用
      auto plugin = PluginRegistry::instance().create(name);
      if (!plugin) continue;
      if (plugin->initialize(registry)) {
        std::cout << "  [OK] " << plugin->info().name << " v" << plugin->info().version << "\n";
        plugins.push_back(std::move(plugin));
      } else {
        std::cout << "  [FAIL] " << name << "\n";
      }
    }

    bus.publish("app.ready", "started");

    for (auto& plugin : plugins) plugin->shutdown();
    return 0;
  }
};

} // namespace core

int runApplication() { return core::Application().run(); }
