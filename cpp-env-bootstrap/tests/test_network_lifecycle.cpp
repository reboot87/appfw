#include <core/plugin.h>
#include <core/service_registry.h>
#include <core/event_bus.h>
#include <gtest/gtest.h>

TEST(NetworkPlugin, LifecycleWithDependencies) {
  core::ServiceRegistry registry;
  registry.registerService<core::EventBus>(
    "core.event_bus", std::make_unique<core::EventBus>());

  auto plugin = core::PluginRegistry::instance().create("network");
  ASSERT_NE(plugin, nullptr);
  EXPECT_TRUE(plugin->initialize(registry));
  EXPECT_EQ(plugin->info().name, "network");
  plugin->shutdown();
}

TEST(NetworkPlugin, FailsGracefullyWithoutDependency) {
  core::ServiceRegistry registry;  // 故意不注册 event_bus
  auto plugin = core::PluginRegistry::instance().create("network");
  ASSERT_NE(plugin, nullptr);
  EXPECT_FALSE(plugin->initialize(registry));  // 应返回 false 而非崩溃
}
