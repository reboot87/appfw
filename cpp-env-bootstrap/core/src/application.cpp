#include <core/application.h>
#include <core/cli.h>
#include <core/core_api.h>
#include <core/plugin_loader.h>
#include <core/stop_token.h>
#include <foundation/plugin.h>
#include <foundation/plugin_manifest.h>
#include <foundation/service_registry.h>
#include <foundation/event_bus.h>
#include <foundation/log.h>
#include <foundation/config.h>
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <chrono>
#include <thread>

namespace appfw {

namespace fs = std::filesystem;

const char* appVersion() { return APP_VERSION; }
const char* gitCommitHash() { return GIT_COMMIT_HASH; }

namespace {

// 宿主始终提供的内置能力
const std::vector<std::string> kBuiltinCapabilities = {"service:core.event_bus"};

// 扫描阶段的候选插件：DLL 路径 + 可选清单 + 是否被版本协商拒绝
struct PluginCandidate {
  std::string dll_path;
  std::string dll_name;
  std::optional<PluginManifest> manifest;
  bool rejected = false;
  std::string reject_reason;
  LoadResult load;
};

std::string defaultPluginDir(IConfig& config) {
#ifdef APPFW_DEFAULT_PLUGIN_DIR
  return config.getString("plugin.dir", APPFW_DEFAULT_PLUGIN_DIR);
#else
  return config.getString("plugin.dir", "plugins");
#endif
}

// 扫描插件目录：匹配 *_plugin.<ext>，读同级清单（不加载 DLL），做版本协商。
std::vector<PluginCandidate> scanCandidates(const std::string& dir, ILogger& logger) {
  std::vector<PluginCandidate> out;
  std::error_code ec;
  if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
    logger.info("plugin directory does not exist: " + dir);
    return out;
  }
  const std::string suffix = PluginLoader::pluginSuffix();
  std::vector<fs::path> files;
  for (auto& e : fs::directory_iterator(dir, ec)) {
    std::error_code eec;
    if (e.is_regular_file(eec)) files.push_back(e.path());
  }
  std::sort(files.begin(), files.end());
  for (auto& p : files) {
    const std::string name = p.filename().string();
    if (name.size() < suffix.size() ||
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) {
      continue;
    }
    PluginCandidate c;
    c.dll_path = p.string();
    c.dll_name = name;
    // 清单与 DLL 同级，约定命名 <name>_plugin.json。GCC/MinGW 会给共享库
    // 加 "lib" 前缀（lib<name>_plugin.dll / .so / .dylib），先按 DLL 原名
    // 找，找不到则去掉 "lib" 前缀再找一次（跨平台兼容 MSVC / MinGW / Linux）。
    fs::path mpath = p;
    mpath.replace_extension(".json");
    {
      std::error_code mec;
      if (!fs::exists(mpath, mec)) {
        const std::string stem = p.stem().string();
        if (stem.size() > 3 && stem.compare(0, 3, "lib") == 0) {
          fs::path alt = p.parent_path() / (stem.substr(3) + ".json");
          if (fs::exists(alt, mec)) mpath = alt;
        }
      }
    }
#ifdef APPFW_HAS_NLOHMANN
    auto mr = loadPluginManifest(mpath.string());
    if (mr.ok()) {
      c.manifest = std::move(mr.value());
      if (c.manifest->api_version.has_value() &&
          *c.manifest->api_version != kPluginApiVersion) {
        c.rejected = true;
        c.reject_reason =
            "api_version mismatch (manifest=" + std::to_string(*c.manifest->api_version) +
            ", host=" + std::to_string(kPluginApiVersion) + ")";
      }
    } else if (fs::exists(mpath, ec)) {
      // 文件存在但解析失败 → warn，按无清单处理（向后兼容，不拒绝加载）
      logger.warn("manifest parse failed [" + name + "]: " + mr.error().message +
                  " — loading without manifest metadata");
    }
#else
    (void)mpath;
#endif
    out.push_back(std::move(c));
  }
  return out;
}

std::string join(const std::vector<std::string>& v, const char* sep) {
  std::string out;
  for (size_t i = 0; i < v.size(); ++i) {
    if (i) out += sep;
    out += v[i];
  }
  return out;
}

} // namespace

// ---- Application：依赖通过构造注入 ----
class Application {
public:
  Application(appfw::ILogger& logger, appfw::IConfig& config, bool foreground = false)
    : logger_(logger), config_(config), loader_(logger), foreground_(foreground) {}

  int runLifecycle() {
    logger_.info(std::string("App v") + appVersion() + " (" + gitCommitHash() + ")");

    ServiceRegistry registry;
    registerBuiltinServices(registry);

    // ---- 阶段 1：扫描目录、读清单、版本协商（不加载 DLL）----
    const std::string plugin_dir = defaultPluginDir(config_);
    auto candidates = scanCandidates(plugin_dir, logger_);

    // ---- 阶段 2：加载未被拒绝的 DLL ----
    size_t loaded = 0, failed = 0, rejected = 0;
    for (auto& c : candidates) {
      if (c.rejected) {
        ++rejected;
        logger_.warn("plugin rejected [" + c.dll_name + "]: " + c.reject_reason);
        continue;
      }
      c.load = loader_.loadOne(c.dll_path);
      if (c.load.success) ++loaded;
      else {
        ++failed;
        logger_.error("plugin load failed [" + c.dll_name + "]: " + c.load.error);
      }
    }
    if (!candidates.empty()) {
      logger_.info("plugin scan: " + std::to_string(loaded) + " loaded" +
                   (failed ? ", " + std::to_string(failed) + " failed" : "") +
                   (rejected ? ", " + std::to_string(rejected) + " rejected" : ""));
    }

    // ---- 阶段 3：按清单构建 name→manifest 映射 + 全局能力集 ----
    std::unordered_map<std::string, PluginManifest> manifest_by_name;
    std::unordered_set<std::string> provided(kBuiltinCapabilities.begin(),
                                             kBuiltinCapabilities.end());
    for (auto& c : candidates) {
      if (!c.manifest.has_value()) continue;
      const auto& m = *c.manifest;
      // 交叉核对：清单名是否与该 DLL 实际注册的插件名一致
      if (c.load.success && !c.load.plugin_names.empty()) {
        bool name_matches = false;
        for (const auto& pn : c.load.plugin_names) {
          if (pn == m.name) { name_matches = true; break; }
        }
        if (!name_matches) {
          logger_.warn("manifest name '" + m.name + "' does not match registered plugin(s) [" +
                       join(c.load.plugin_names, ", ") + "] in " + c.dll_name);
        }
      }
      manifest_by_name[m.name] = m;
      for (const auto& cap : m.provides) provided.insert(cap);
    }

    // ---- 阶段 4：拓扑排序（按 registerFactory 携带的依赖）----
    TopologyOrder topo = PluginRegistry::instance().topologicalOrder();
    for (const auto& [name, reason] : topo.skipped) {
      logger_.warn("plugin skipped [" + name + "]: " + reason);
    }

    // ---- 阶段 5：能力校验 + 按 topo 序初始化 ----
    std::vector<std::string> init_order;
    for (const auto& name : topo.order) {
      auto mit = manifest_by_name.find(name);
      if (mit != manifest_by_name.end()) {
        std::vector<std::string> missing;
        for (const auto& req : mit->second.requires_) {
          if (!provided.count(req)) missing.push_back(req);
        }
        if (!missing.empty()) {
          logger_.error("plugin '" + name +
                        "' skipped: required capabilities not satisfied: " +
                        join(missing, ", "));
          continue;
        }
      }
      init_order.push_back(name);
    }

    for (const auto& name : init_order) {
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

      // 交叉核对清单与 info()（不一致仅 warn，不阻断）
      auto mit = manifest_by_name.find(name);
      if (mit != manifest_by_name.end()) {
        const auto& info = plugin->info();
        if (info.name != mit->second.name)
          pluginLog->warn("manifest name '" + mit->second.name + "' != info name '" + info.name + "'");
        if (!info.version.empty() && info.version != mit->second.version)
          pluginLog->warn("manifest version '" + mit->second.version + "' != info version '" + info.version + "'");
      }

      try {
        if (plugin->initialize(pluginCtx)) {
          pluginLog->info("plugin loaded v" + plugin->info().version);
          plugins_.push_back(std::move(plugin));
        } else {
          pluginLog->error("plugin initialize failed");
          try { plugin->shutdown(); } catch (...) {}
          try { plugin->destroy(); } catch (...) {}
        }
      } catch (const std::exception& e) {
        pluginLog->error(std::string("plugin initialize exception: ") + e.what());
        try { plugin->shutdown(); } catch (...) {}
        try { plugin->destroy(); } catch (...) {}
      } catch (...) {
        pluginLog->error("plugin initialize threw non-standard exception");
        try { plugin->shutdown(); } catch (...) {}
        try { plugin->destroy(); } catch (...) {}
      }
    }
    PluginRegistry::instance().setCurrentPlugin("");

    if (auto* bus = registry.getService<EventBus>()) {
      bus->publish("app.ready", "started");
      bus->flush();
    }

    // ---- 阶段 5.5：foreground 模式阻塞运行，直到收到停止请求 ----
    if (foreground_) {
      logger_.info("running in foreground, waiting for stop signal (Ctrl-C / SIGTERM) ...");
      while (!isStopRequested()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
      logger_.info("stop requested, shutting down ...");
    }

    // ---- 阶段 6：shutdown（逆初始化顺序：先关依赖方，再关被依赖方）----
    logger_.info("shutdown phase");
    for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it) {
      try { (*it)->shutdown(); } catch (...) {}
    }
    // ---- 阶段 6.5：destroy（逆序；在析构前、DLL 仍在内存时执行）----
    logger_.info("destroy phase");
    for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it) {
      try { (*it)->destroy(); } catch (...) {}
    }
    logger_.info("destroy done, clearing plugins...");
    plugins_.clear();    // 先析构所有 IPlugin（虚表还在 DLL 里）
    logger_.info("plugins cleared");

    // runLifecycle() 结束后 ServiceRegistry 析构 → EventBus 析构 → worker 线程 join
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
  bool foreground_ = false;
};

// list-plugins：扫描 *.json 清单，不加载 DLL
static int cmdListPlugins(const std::vector<std::string>& args, ILogger& logger, IConfig& config) {
#ifdef APPFW_HAS_NLOHMANN
  std::string dir = defaultPluginDir(config);
  for (size_t i = 0; i + 1 < args.size(); ++i) {
    if (args[i] == "--plugin-dir") dir = args[i + 1];
  }
  std::error_code ec;
  if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
    std::cout << "plugin directory not found: " << dir << "\n";
    (void)logger;
    return 0;
  }
  std::vector<fs::path> jsons;
  for (auto& e : fs::directory_iterator(dir, ec)) {
    std::error_code eec;
    if (e.is_regular_file(eec) && e.path().extension() == ".json") {
      jsons.push_back(e.path());
    }
  }
  std::sort(jsons.begin(), jsons.end());
  std::cout << "Plugins in " << dir << ":\n";
  bool any = false;
  for (auto& p : jsons) {
    auto mr = loadPluginManifest(p.string());
    if (!mr.ok()) {
      std::cout << "  [invalid manifest] " << p.filename().string()
                << ": " << mr.error().message << "\n";
      continue;
    }
    any = true;
    const auto& m = mr.value();
    std::cout << "  " << m.name << " v" << m.version;
    if (m.api_version.has_value()) std::cout << " (api " << *m.api_version << ")";
    if (!m.description.empty()) std::cout << " - " << m.description;
    std::cout << "\n";
    if (!m.dependencies.empty()) std::cout << "    depends:  " << join(m.dependencies, ", ") << "\n";
    if (!m.provides.empty())     std::cout << "    provides: " << join(m.provides, ", ") << "\n";
    if (!m.requires_.empty())    std::cout << "    requires: " << join(m.requires_, ", ") << "\n";
  }
  if (!any) std::cout << "  (no plugin manifests found)\n";
  (void)logger;
  return 0;
#else
  (void)args; (void)logger; (void)config;
  std::cout << "manifest support disabled (built without nlohmann json)\n";
  return 0;
#endif
}

int runApplication(int argc, char** argv, appfw::ILogger& logger, appfw::IConfig& config) {
  CliApp cli;
  cli.registerCommand("run", "run the application (default; --foreground/-f to block until stop)",
    [&](const std::vector<std::string>& args, ILogger&) {
      bool foreground = config.getBool("app.foreground", false);
      for (const auto& a : args) {
        if (a == "--foreground" || a == "-f") foreground = true;
      }
      Application app(logger, config, foreground);
      return app.runLifecycle();
    });
  cli.registerCommand("version", "print version information",
    [&](const std::vector<std::string>&, ILogger&) {
      std::cout << "App v" << appVersion() << " (" << gitCommitHash() << ")\n";
      std::cout << "Plugin API version: " << kPluginApiVersion << "\n";
      return 0;
    });
  cli.registerCommand("list-plugins", "list plugin manifests without loading DLLs",
    [&](const std::vector<std::string>& a, ILogger& l) {
      return cmdListPlugins(a, l, config);
    });
  return cli.run(argc, argv, logger);
}

} // namespace appfw
