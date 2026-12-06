#include <core/application.h>
#include <core/cli.h>
#include <core/core_api.h>
#include <core/plugin_loader.h>
#include <core/stop_token.h>
#include <foundation/plugin.h>
#include <foundation/plugin_manifest.h>
#include <foundation/rpc_transport.h>
#include <foundation/service_registry.h>
#include <foundation/event_bus.h>
#include <foundation/log.h>
#include <foundation/config.h>
#include "control_server.h"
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

// 清单中的单个插件条目及其状态。
struct ManifestEntry {
  PluginManifest manifest;
  bool rejected = false;          // 条目级拒绝（多插件清单中 api_version 不符等）
  std::string reject_reason;
};

// 扫描阶段的候选插件：DLL 路径 + 一个或多个清单条目 + 整 DLL 是否被拒绝。
struct PluginCandidate {
  std::string dll_path;
  std::string dll_name;
  int schema_version = 1;
  std::vector<ManifestEntry> manifests;   // 0..N；无清单为空
  bool rejected = false;                  // 整 DLL 拒绝（schema 不支持 / 单条目 api 不符）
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

// V3-9 控制通道：run/stop/status 三端共用同一组配置键，保证默认一致。
std::string controlEndpointName(IConfig& config) {
  return config.getString("app.control.endpoint", "app-control");
}

std::string controlPidfilePath(IConfig& config) {
  std::error_code ec;
  fs::path tmp = fs::temp_directory_path(ec);
  if (ec) tmp = ".";
  const std::string def =
      (tmp / ("appfw-" + controlEndpointName(config) + ".pid")).string();
  return config.getString("app.control.pidfile", def);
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
    auto mr = loadPluginManifestFile(mpath.string());
    if (mr.ok()) {
      c.schema_version = mr.value().schema_version;
      const bool isMulti = mr.value().plugins.size() > 1;
      for (auto& m : mr.value().plugins) {
        ManifestEntry e;
        e.manifest = std::move(m);
        if (e.manifest.api_version.has_value() &&
            *e.manifest.api_version != kPluginApiVersion) {
          const std::string reason =
              "api_version mismatch (manifest=" + std::to_string(*e.manifest.api_version) +
              ", host=" + std::to_string(kPluginApiVersion) + ")";
          if (isMulti) {
            // 多插件清单：只拒绝该条目，同 DLL 其他插件照常初始化
            e.rejected = true;
            e.reject_reason = reason;
          } else {
            // 单条目清单：保持整 DLL 拒绝（V3-4/V3-5 行为）
            c.rejected = true;
            c.reject_reason = reason;
          }
        }
        c.manifests.push_back(std::move(e));
      }
    } else if (isManifestSchemaVersionError(mr.error())) {
      // schema 不支持 → 整 DLL 拒绝（不用旧语义误读新格式）
      c.rejected = true;
      c.reject_reason = mr.error().message;
    } else if (fs::exists(mpath, ec)) {
      // 文件存在但解析失败（缺字段等）→ warn，按无清单处理（向后兼容，不拒绝加载）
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

    // ---- 阶段 0：foreground 单实例守卫 + 控制通道（必须在扫描/加载插件之前）----
    // 已有实例时直接退出 1，此时尚未加载任何插件，无需清理。
    std::unique_ptr<ControlServer> control;
    if (foreground_) {
      if (ControlServer::available()) {
        control = std::make_unique<ControlServer>(
            controlEndpointName(config_), controlPidfilePath(config_),
            appVersion(), gitCommitHash());
        Error controlError;
        if (!control->start(controlError)) {
          logger_.error("control channel start failed: " + controlError.message);
          return 1;
        }
        logger_.info("control channel listening (endpoint '" +
                     controlEndpointName(config_) + "')");
      } else {
        logger_.info("control channel unavailable (built without json support); "
                     "stop via Ctrl-C / SIGTERM");
      }
    }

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

    // 条目级被拒绝的插件名（多插件清单中 api_version 不符）—— 初始化阶段跳过。
    std::unordered_set<std::string> rejected_plugin_names;

    // ---- 阶段 3：按清单条目构建 name→manifest 映射 + 全局能力集 ----
    std::unordered_map<std::string, PluginManifest> manifest_by_name;
    std::unordered_set<std::string> provided(kBuiltinCapabilities.begin(),
                                             kBuiltinCapabilities.end());
    for (auto& c : candidates) {
      std::unordered_set<std::string> declared;
      for (auto& e : c.manifests) {
        const auto& m = e.manifest;
        declared.insert(m.name);
        if (e.rejected) {
          rejected_plugin_names.insert(m.name);
          logger_.warn("plugin rejected [" + m.name + "] in " + c.dll_name +
                       ": " + e.reject_reason);
          continue;
        }
        // 交叉核对：声明名是否与该 DLL 实际注册的插件名一致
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
      // 反向核对：DLL 注册了但清单未声明的插件名（仅 warn，不阻断）
      if (c.load.success && !c.load.plugin_names.empty()) {
        for (const auto& pn : c.load.plugin_names) {
          if (!declared.count(pn)) {
            logger_.warn("registered plugin '" + pn + "' has no manifest entry in " +
                         c.dll_name + " — loading without manifest metadata");
          }
        }
      }
    }

    // ---- 阶段 4：拓扑排序（按 registerFactory 携带的依赖）----
    TopologyOrder topo = PluginRegistry::instance().topologicalOrder();
    for (const auto& [name, reason] : topo.skipped) {
      logger_.warn("plugin skipped [" + name + "]: " + reason);
    }

    // ---- 阶段 5：能力校验 + 按 topo 序初始化 ----
    std::vector<std::string> init_order;
    for (const auto& name : topo.order) {
      if (rejected_plugin_names.count(name)) continue;   // 多插件清单条目级拒绝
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

    // 控制通道快照：只报告成功 initialize 的插件（与 plugins_ 一致）。
    if (control) {
      std::vector<std::string> loadedNames;
      loadedNames.reserve(plugins_.size());
      for (const auto& p : plugins_) loadedNames.push_back(p->info().name);
      control->setPlugins(std::move(loadedNames));
    }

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
    auto mr = loadPluginManifestFile(p.string());
    if (!mr.ok()) {
      std::cout << "  [invalid manifest] " << p.filename().string()
                << ": " << mr.error().message << "\n";
      continue;
    }
    any = true;
    const auto& f = mr.value();
    const std::string fname = p.filename().string();
    for (const auto& m : f.plugins) {
      std::cout << "  " << m.name << " v" << m.version
                << " (schema " << f.schema_version << ")";
      if (m.api_version.has_value()) std::cout << " (api " << *m.api_version << ")";
      if (!m.description.empty()) std::cout << " - " << m.description;
      std::cout << "  [" << fname << "]\n";
      if (!m.dependencies.empty()) std::cout << "    depends:  " << join(m.dependencies, ", ") << "\n";
      if (!m.provides.empty())     std::cout << "    provides: " << join(m.provides, ", ") << "\n";
      if (!m.requires_.empty())    std::cout << "    requires: " << join(m.requires_, ", ") << "\n";
    }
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

// V3-9: 跨进程控制。连接失败（无实例）打印 no running instance 返回 0（幂等）；
// 连接成功但调用失败属异常 → 打印错误返回 1；桩构建降级返回 2。
static int cmdStop(const std::vector<std::string>& args, ILogger& logger, IConfig& config) {
  (void)args; (void)logger;
#ifndef APPFW_HAS_NLOHMANN
  (void)config;
  std::cout << "control channel unavailable (built without json support)\n";
  return 2;
#else
  Error err;
  auto client = createRpcClient(rpcEndpoint(controlEndpointName(config)), err);
  if (!client) {
    std::cout << "no running instance\n";
    return 0;
  }
  auto res = client->call("app.stop", nullptr);
  client->close();
  if (!res.ok()) {
    std::cout << "stop failed: " << res.error().message << "\n";
    return 1;
  }
  std::cout << "stopped instance pid " << res.value()["pid"].get<long long>() << "\n";
  return 0;
#endif
}

static int cmdStatus(const std::vector<std::string>& args, ILogger& logger, IConfig& config) {
  (void)args; (void)logger;
#ifndef APPFW_HAS_NLOHMANN
  (void)config;
  std::cout << "control channel unavailable (built without json support)\n";
  return 2;
#else
  Error err;
  auto client = createRpcClient(rpcEndpoint(controlEndpointName(config)), err);
  if (!client) {
    std::cout << "no running instance\n";
    return 0;
  }
  auto res = client->call("app.status", nullptr);
  client->close();
  if (!res.ok()) {
    std::cout << "status failed: " << res.error().message << "\n";
    return 1;
  }
  const auto& j = res.value();
  std::cout << "pid: " << j["pid"].get<long long>() << "\n";
  std::cout << "version: " << j["version"].get<std::string>()
            << " (" << j["commit"].get<std::string>() << ")\n";
  std::cout << "started_at: " << j["started_at"].get<std::string>() << "\n";
  std::cout << "plugins:";
  for (const auto& p : j["plugins"]) {
    std::cout << " " << p.get<std::string>();
  }
  std::cout << "\n";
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
  cli.registerCommand("stop", "request graceful stop of a running foreground instance",
    [&](const std::vector<std::string>& a, ILogger& l) {
      return cmdStop(a, l, config);
    });
  cli.registerCommand("status", "query a running foreground instance (pid/version/plugins)",
    [&](const std::vector<std::string>& a, ILogger& l) {
      return cmdStatus(a, l, config);
    });
  return cli.run(argc, argv, logger);
}

} // namespace appfw
