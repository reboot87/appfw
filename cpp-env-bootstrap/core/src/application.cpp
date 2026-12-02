#include <core/application.h>
#include <core/core_api.h>
#include <foundation/plugin.h>
#include <core/plugin_loader.h>
#include <foundation/service_registry.h>
#include <foundation/event_bus.h>
#include <foundation/log.h>
#include <foundation/config.h>
#include <vector>
#include <unordered_map>
#include <algorithm>

namespace appfw {

const char* appVersion() { return APP_VERSION; }
const char* gitCommitHash() { return GIT_COMMIT_HASH; }

// ---- Application：依赖通过构造注入 ----
class Application {
public:
  Application(appfw::ILogger& logger, appfw::IConfig& config)
    : logger_(logger), config_(config), loader_(logger) {}

  int run() {
    logger_.info(std::string("App v") + appVersion() + " (" + gitCommitHash() + ")");

    ServiceRegistry registry;
    registerBuiltinServices(registry);

    // ---- 阶段 1：运行时扫描插件目录 ----
    // 默认目录优先用构建期注入的绝对路径（CMake 的 $<TARGET_FILE_DIR:plugin_network>）。
    // 否则 VS 多配置生成器会把 app.exe 放到 bin/<Config>/、插件放到 bin/plugins/，
    // 相对路径 "plugins" 从 cwd 解析会找不到插件。
#ifdef APPFW_DEFAULT_PLUGIN_DIR
    std::string plugin_dir = config_.getString("plugin.dir", APPFW_DEFAULT_PLUGIN_DIR);
#else
    std::string plugin_dir = config_.getString("plugin.dir", "plugins");
#endif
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

      // 隔离插件构造异常：构造函数可能抛 std::exception 或任意类型，
      // 不能让单个坏插件终止整个应用。
      std::unique_ptr<IPlugin> plugin;
      try {
        plugin = PluginRegistry::instance().create(name);
      } catch (const std::exception& e) {
        logger_.error("plugin '" + name + "' construction exception: " + e.what());
        continue;
      } catch (...) {
        logger_.error("plugin '" + name + "' construction threw non-standard exception");
        continue;
      }
      if (!plugin) continue;

      auto pluginLog = logger_.withContext(name);
      PluginContext pluginCtx{registry, logger_, config_};

      try {
        if (plugin->initialize(pluginCtx)) {
          pluginLog->info("plugin loaded v" + plugin->info().version);
          plugins_.push_back(std::move(plugin));
        } else {
          pluginLog->error("plugin initialize failed");
          // initialize 可能已订阅事件/注册服务，失败要回滚
          try { plugin->shutdown(); } catch (...) {}
        }
      } catch (const std::exception& e) {
        pluginLog->error(std::string("plugin initialize exception: ") + e.what());
        try { plugin->shutdown(); } catch (...) {}
      } catch (...) {
        // 插件抛非 std::exception（throw 42 / 自定义类型）也要隔离，
        // 否则会一路逃出 run() → main 只 catch std::exception → std::terminate。
        pluginLog->error("plugin initialize threw non-standard exception");
        try { plugin->shutdown(); } catch (...) {}
      }
    }
    PluginRegistry::instance().setCurrentPlugin("");

    // 发一个启动完成事件
    if (auto* bus = registry.getService<EventBus>()) {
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
    registry.emplaceService<EventBus>();
  }

  appfw::ILogger& logger_;
  appfw::IConfig& config_;
  PluginLoader loader_;                              // 必须在 plugins_ 之后析构
  std::vector<std::unique_ptr<IPlugin>> plugins_;
};

int runApplication(appfw::ILogger& logger, appfw::IConfig& config) {
  return Application(logger, config).run();
}

} // namespace appfw
