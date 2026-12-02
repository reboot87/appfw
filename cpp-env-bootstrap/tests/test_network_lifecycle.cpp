#include "test_support/capturing_logger.h"
#include <core/event_bus.h>
#include <core/plugin.h>
#include <core/plugin_loader.h>
#include <core/service_registry.h>
#include <foundation/config.h>
#include <gtest/gtest.h>
#include <filesystem>

#if defined(_WIN32)
  #include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {

// 找出测试 exe 自己所在的目录（不依赖 cwd）
fs::path exeDir() {
#if defined(_WIN32)
  wchar_t buf[MAX_PATH] = {};
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  if (n > 0 && n < MAX_PATH) {
    fs::path p(buf);
    return p.parent_path();
  }
  return fs::current_path();
#else
  return fs::current_path();
#endif
}

// 解析插件目录：优先用 CMake 注入的 APPFW_PLUGIN_DIR 宏；
// 没有就从 exe 所在目录拼 "plugins" 子目录。
// 这样 ctest 从任何 cwd 跑都能找到。
fs::path resolvePluginDir() {
#ifdef APPFW_PLUGIN_DIR
  fs::path configured(APPFW_PLUGIN_DIR);
  if (fs::exists(configured)) return configured;
#endif
  fs::path d = exeDir() / "plugins";
  if (fs::exists(d)) return d;
  return exeDir();  // 最后兜底
}

core::PluginContext makeContext(core::ServiceRegistry& registry,
                                foundation::ILogger& logger,
                                foundation::IConfig& config) {
  return core::PluginContext{registry, logger, config};
}

bool hasEntry(const CapturingLogger& logger,
              const std::string& level,
              const std::string& message) {
  for (const auto& entry : logger.entries()) {
    if (entry.level == level && entry.message == message) {
      return true;
    }
  }
  return false;
}

} // namespace

// 整个测试套件开始时加载插件 DLL，结束时卸载
class NetworkPluginTestSuite : public ::testing::Test {
protected:
  // logger_ 必须是 static member（进程生命周期），不能在 SetUpTestSuite 里
  // 声明为局部变量 —— loader_ 持有它的引用，会活到 TearDownTestSuite，
  // 之后才析构。局部变量会导致悬空引用（虽然目前析构没写日志所以没炸）。
  static CapturingLogger logger_;
  static std::unique_ptr<core::PluginLoader> loader_;
  static bool loaded_;

  static void SetUpTestSuite() {
    loader_ = std::make_unique<core::PluginLoader>(logger_);

    auto dir = resolvePluginDir();
    auto results = loader_->loadFromDirectory(dir.string());

    loaded_ = false;
    for (auto& r : results) {
      if (r.success && !r.plugin_names.empty()) {
        loaded_ = true;
        break;
      }
    }
  }

  static void TearDownTestSuite() {
    loader_.reset();  // 析构 loader_，此时 logger_ 还活着（进程退出才析构）
  }
};

CapturingLogger NetworkPluginTestSuite::logger_;
std::unique_ptr<core::PluginLoader> NetworkPluginTestSuite::loader_;
bool NetworkPluginTestSuite::loaded_ = false;

TEST_F(NetworkPluginTestSuite, LifecycleWithInjectedDependencies) {
  // 插件 DLL 必须先加载（SetUpTestSuite 里做了）
  if (!NetworkPluginTestSuite::loaded_) {
    GTEST_SKIP() << "network_plugin.dll not found — build plugin first";
  }

  core::ServiceRegistry registry;
  registry.registerService<core::EventBus>(
    "core.event_bus", std::make_unique<core::EventBus>());

  CapturingLogger logger;
  foundation::MapConfig config;
  auto ctx = makeContext(registry, logger, config);

  auto plugin = core::PluginRegistry::instance().create("network");
  ASSERT_NE(plugin, nullptr);
  EXPECT_TRUE(plugin->initialize(ctx));
  EXPECT_EQ(plugin->info().name, "network");

  EXPECT_TRUE(hasEntry(logger, "INFO", "network plugin initializing"));
  plugin->shutdown();
  EXPECT_TRUE(hasEntry(logger, "INFO", "network plugin shutting down"));
}

TEST_F(NetworkPluginTestSuite, FailsGracefullyWithoutDependency) {
  if (!NetworkPluginTestSuite::loaded_) {
    GTEST_SKIP() << "network_plugin.dll not found — build plugin first";
  }

  core::ServiceRegistry registry;  // 故意不注册 event_bus
  CapturingLogger logger;
  foundation::MapConfig config;
  auto ctx = makeContext(registry, logger, config);

  auto plugin = core::PluginRegistry::instance().create("network");
  ASSERT_NE(plugin, nullptr);
  EXPECT_FALSE(plugin->initialize(ctx));  // 应返回 false 而非崩溃
  EXPECT_TRUE(hasEntry(logger, "ERROR", "core.event_bus not available"));
}
