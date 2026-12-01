#include <core/logging.h>
#include <core/plugin.h>
#include <core/service_registry.h>
#include <gtest/gtest.h>
#include <vector>
#include <string>

// 测试用 sink：捕获 core 的日志输出
class CapturingSink : public core::ILogSink {
public:
  void write(core::LogLevel level, std::string_view message) override {
    entries.push_back({level, std::string(message)});
  }
  struct Entry { core::LogLevel level; std::string message; };
  std::vector<Entry> entries;
};

TEST(CoreLog, UsesBuiltinSinkBefore takeover) {
  core::CoreLog::clearSink();
  // 未接管时写日志不应崩溃（内置 sink 生效）
  EXPECT_NO_THROW(core::CoreLog::write(core::LogLevel::Info, "before takeover"));
}

TEST(CoreLog, FlushesBufferedLogsOnTakeover) {
  core::CoreLog::clearSink();
  core::CoreLog::write(core::LogLevel::Warn, "early message");

  CapturingSink sink;
  core::CoreLog::setSink(&sink);

  ASSERT_FALSE(sink.entries.empty());
  bool found = false;
  for (const auto& e : sink.entries)
    if (e.message.find("early message") != std::string::npos) found = true;
  EXPECT_TRUE(found) << "启动期日志应在接管时 flush 到新 sink";

  core::CoreLog::clearSink();
}

TEST(CoreLog, RoutesToInstalledSink) {
  CapturingSink sink;
  core::CoreLog::setSink(&sink);
  core::CoreLog::write(core::LogLevel::Error, "routed message");
  ASSERT_FALSE(sink.entries.empty());
  EXPECT_EQ(sink.entries.back().message, "routed message");
  core::CoreLog::clearSink();
}

TEST(LoggingPlugin, TakesOverCoreSink) {
  core::ServiceRegistry registry;
  auto plugin = core::PluginRegistry::instance().create("logging");
  if (!plugin) GTEST_SKIP() << "logging plugin not built in this configuration";
  EXPECT_TRUE(plugin->initialize(registry));
  EXPECT_TRUE(registry.has("core.logger"));
  plugin->shutdown();
  EXPECT_NO_THROW(core::CoreLog::write(core::LogLevel::Info, "after shutdown"));
}
