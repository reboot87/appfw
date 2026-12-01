#include <core/core_api.h>
#include <core/plugin.h>
#include <core/service_registry.h>
#include <core/event_bus.h>
#include <core/logging.h>
#include <iostream>
#include <vector>
#include <unordered_map>
#include <algorithm>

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

// ---- Application：两阶段加载插件 ----
class Application {
public:
  int run() {
    CORE_LOG_INFO(std::string("App v") + appVersion() + " (" + gitCommitHash() + ")");

    ServiceRegistry registry;
    EventBus bus;
    registry.registerService<EventBus>("core.event_bus", std::make_unique<EventBus>());

    auto names = PluginRegistry::instance().names();
    CORE_LOG_INFO("Registered plugins: " + std::to_string(names.size()));

    // 阶段 1：基础服务插件（logging 最先，其他插件 initialize 时才能拿到日志）
    // 阶段 2：其余插件
    auto loadOne = [&](const std::string& name) {
      PluginRegistry::instance().setCurrentPlugin(name);  // 崩溃/日志上下文
      auto plugin = PluginRegistry::instance().create(name);
      if (!plugin) return;
      if (plugin->initialize(registry)) {
        CORE_LOG_INFO("plugin loaded: " + plugin->info().name +
                      " v" + plugin->info().version);
        plugins_.push_back(std::move(plugin));
      } else {
        // 关键：即便日志插件没加载，这行也会由 core 内置 sink 输出
        CORE_LOG_ERROR("plugin initialize failed: " + name);
      }
    };

    // 基础服务层优先：logging 排最前
    const std::vector<std::string> fundamental{"logging"};
    for (const auto& name : fundamental) {
      auto it = std::find(names.begin(), names.end(), name);
      if (it != names.end()) { loadOne(name); names.erase(it); }
    }
    for (const auto& name : names) loadOne(name);

    bus.publish("app.ready", "started");

    // 逆序关闭；先关业务插件，最后关日志插件（日志要活到最后）
    for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it)
      (*it)->shutdown();
    return 0;
  }

private:
  std::vector<std::unique_ptr<IPlugin>> plugins_;
};

} // namespace core

int runApplication() { return core::Application().run(); }
