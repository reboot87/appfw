#include <core/application.h>
#include <core/core_api.h>
#include <core/plugin.h>
#include <core/plugin_loader.h>
#include <core/service_registry.h>
#include <core/event_bus.h>
#include <foundation/log.h>
#include <foundation/config.h>
#include <vector>
#include <unordered_map>

namespace core {

const char* appVersion() { return APP_VERSION; }
const char* gitCommitHash() { return GIT_COMMIT_HASH; }

// ===== EventBus =====

EventBus::Impl::Impl() : worker([this] { run(); }) {}

EventBus::Impl::~Impl() {
  // 必须同时 notify cv（唤醒 worker）**和** done_cv（唤醒可能在 flush() 等待的线程）。
  // 只 notify cv 会导致：flush() 正在 done_cv.wait() → worker 因 stop 退出循环
  //   → 没人再 notify done_cv → flush() 永远不返回 → 死锁。
  {
    std::lock_guard<std::mutex> lock(mutex);
    stop = true;
  }
  cv.notify_all();
  done_cv.notify_all();
  if (worker.joinable()) worker.join();
}

void EventBus::Impl::run() {
  while (true) {
    std::vector<Event> batch;
    bool should_stop = false;

    {
      std::unique_lock<std::mutex> lock(mutex);
      cv.wait(lock, [&] { return !pending.empty() || stop; });

      // 把队列整体搬出锁外执行 —— handler 可能耗时长、也可能递归 publish
      batch = std::move(pending);
      if (!batch.empty()) in_flight++;  // 标记这批开始执行

      if (stop && batch.empty()) {
        should_stop = true;  // 空队列 + stop → 立刻退出循环
      }
    }

    for (auto& e : batch) {
      // 每次派发也要短暂加锁找 handlers（subscribe/clear 会改 handlers）
      std::vector<EventBus::Handler> copy;
      {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = handlers.find(e.topic);
        if (it != handlers.end()) copy = it->second;
      }
      for (auto& h : copy) {
        try { h(e.payload); } catch (...) { /* 吞掉 handler 异常，不让一个坏 handler 杀了总线 */ }
      }
    }

    // 这批 handler 全执行完了 → in_flight--，通知可能在等的 flush()
    // 注意：只有 batch 非空时才 -- —— 条件 ++ / 条件 -- 对称，
    // 否则 stop && pending 空时 0-- 下溢 size_t → flush 永远等不到
    if (!batch.empty()) {
      std::lock_guard<std::mutex> lock(mutex);
      in_flight--;
      if (pending.empty() && in_flight == 0) done_cv.notify_all();
    }

    if (should_stop) break;
  }
}

EventBus::EventBus() : impl_(std::make_unique<Impl>()) {}

EventBus::~EventBus() {
  // 先 drain 完队列再让 Impl 析构（Impl::~Impl 会设 stop + join）
  flush();
}

void EventBus::subscribe(const std::string& topic, Handler handler) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->handlers[topic].push_back(std::move(handler));
}

void EventBus::publish(const std::string& topic, const std::string& payload) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->pending.push_back({topic, payload});
  impl_->cv.notify_one();
}

void EventBus::flush() {
  std::unique_lock<std::mutex> lock(impl_->mutex);
  // 必须同时满足：队列为空 **且** 没有正在执行的 handler
  // 否则 handler 内部递归 publish 后 pending 又被填满，in_flight > 0
  impl_->done_cv.wait(lock, [&] {
    return impl_->pending.empty() && impl_->in_flight == 0;
  });
}

void EventBus::clear(const std::string& topic) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->handlers.erase(topic);
}

// ---- Application：依赖通过构造注入 ----
class Application {
public:
  Application(foundation::ILogger& logger, foundation::IConfig& config)
    : logger_(logger), config_(config), loader_(logger) {}

  int run() {
    logger_.info(std::string("App v") + appVersion() + " (" + gitCommitHash() + ")");

    ServiceRegistry registry;
    registerBuiltinServices(registry);

    // ---- 阶段 1：运行时扫描插件目录 ----
    std::string plugin_dir = config_.getString("plugin.dir", "plugins");
    auto results = loader_.loadFromDirectory(plugin_dir);
    size_t loaded = 0, failed = 0;
    for (auto& r : results) {
      if (r.success) ++loaded;
      else ++failed;
    }
    if (!results.empty()) {
      logger_.info("plugin scan: " + std::to_string(loaded) + " loaded"
                 + (failed ? ", " + std::to_string(failed) + " failed" : ""));
    }

    // ---- 阶段 2：从 Registry 拿所有已注册的插件，统一 initialize ----
    auto names = PluginRegistry::instance().names();
    logger_.info("Registered plugins: " + std::to_string(names.size()));

    for (const auto& name : names) {
      PluginRegistry::instance().setCurrentPlugin(name);
      auto plugin = PluginRegistry::instance().create(name);
      if (!plugin) continue;

      auto pluginLog = logger_.withContext(name);
      PluginContext pluginCtx{registry, logger_, config_};

      try {
        if (plugin->initialize(pluginCtx)) {
          pluginLog->info("plugin loaded v" + plugin->info().version);
          plugins_.push_back(std::move(plugin));
        } else {
          pluginLog->error("plugin initialize failed");
        }
      } catch (const std::exception& e) {
        pluginLog->error(std::string("plugin initialize exception: ") + e.what());
      }
    }
    PluginRegistry::instance().setCurrentPlugin("");

    // 发一个启动完成事件
    if (auto* bus = registry.acquire<EventBus>("core.event_bus")) {
      bus->publish("app.ready", "started");
      bus->flush();
    }

    // ---- 阶段 3：shutdown + 清理 ----
    logger_.info("shutdown phase");

    for (auto& plugin : plugins_) {
      try { plugin->shutdown(); } catch (...) {}
    }
    logger_.info("shutdown done, clearing plugins...");
    plugins_.clear();    // 先析构所有 IPlugin（虚表还在 DLL 里）
    logger_.info("plugins cleared");

    // run() 结束后 ServiceRegistry 析构 → EventBus 析构 → worker 线程 join
    // 然后 Application 析构 → loader_ 析构 → FreeLibrary
    return 0;
  }

private:
  void registerBuiltinServices(ServiceRegistry& registry) {
    registry.registerService<EventBus>("core.event_bus", std::make_unique<EventBus>());
  }

  foundation::ILogger& logger_;
  foundation::IConfig& config_;
  PluginLoader loader_;                              // 必须在 plugins_ 之后析构
  std::vector<std::unique_ptr<IPlugin>> plugins_;
};

int runApplication(foundation::ILogger& logger, foundation::IConfig& config) {
  return Application(logger, config).run();
}

} // namespace core
