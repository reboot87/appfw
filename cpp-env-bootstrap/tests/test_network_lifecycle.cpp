#include "test_support/capturing_logger.h"
#include <core/event_bus.h>
#include <core/plugin.h>
#include <core/service_registry.h>
#include <foundation/config.h>
#include <gtest/gtest.h>

namespace {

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

TEST(NetworkPlugin, LifecycleWithInjectedDependencies) {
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

TEST(NetworkPlugin, FailsGracefullyWithoutDependency) {
  core::ServiceRegistry registry;  // 故意不注册 event_bus
  CapturingLogger logger;
  foundation::MapConfig config;
  auto ctx = makeContext(registry, logger, config);

  auto plugin = core::PluginRegistry::instance().create("network");
  ASSERT_NE(plugin, nullptr);
  EXPECT_FALSE(plugin->initialize(ctx));  // 应返回 false 而非崩溃
  EXPECT_TRUE(hasEntry(logger, "ERROR", "core.event_bus not available"));
}
