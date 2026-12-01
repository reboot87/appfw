#include "test_support/capturing_logger.h"
#include <foundation/config.h>
#include <foundation/log.h>
#include <foundation/log_scope.h>
#include <gtest/gtest.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

TEST(FoundationLog, ImplementationsAreInjectable) {
  CapturingLogger capture;
  foundation::NullLogger nullLogger;

  capture.info("captured");
  EXPECT_NO_THROW(nullLogger.error("discarded"));

  ASSERT_EQ(capture.entries().size(), 1u);
  EXPECT_EQ(capture.entries()[0].level, "INFO");
  EXPECT_EQ(capture.entries()[0].message, "captured");
  EXPECT_TRUE(capture.entries()[0].context.empty());
}

TEST(FoundationLog, WithContextSharesSinkAndPrefixesContext) {
  CapturingLogger root;
  auto network = root.withContext("network");
  auto worker = network->withContext("worker");

  worker->warn("started");

  ASSERT_EQ(root.entries().size(), 1u);
  EXPECT_EQ(root.entries()[0].level, "WARN");
  EXPECT_EQ(root.entries()[0].context, "network.worker");
  EXPECT_EQ(root.entries()[0].message, "started");
}

TEST(FoundationLog, DefaultImplementationsAreAvailable) {
  foundation::StdoutLogger stdoutLogger;
  auto scoped = stdoutLogger.withContext("test");
  EXPECT_NE(scoped, nullptr);

  foundation::NullLogger nullLogger;
  EXPECT_NE(nullLogger.withContext("test"), nullptr);
}

TEST(FoundationLogScope, RoutesToScopeAndFallsBackToNull) {
  foundation::logInfo("before scope");  // 无作用域：走 NullLogger，不崩
  EXPECT_NO_THROW(foundation::logError("still safe"));

  CapturingLogger capture;
  {
    foundation::ScopedLogger scope(capture);
    foundation::logInfo("scoped message");
  }

  ASSERT_EQ(capture.entries().size(), 1u);
  EXPECT_EQ(capture.entries()[0].level, "INFO");
  EXPECT_EQ(capture.entries()[0].message, "scoped message");

  foundation::logInfo("after scope");  // 作用域结束：不再进入 capture
  EXPECT_EQ(capture.entries().size(), 1u);
}

TEST(FoundationConfig, SetGetAndDefaults) {
  foundation::MapConfig config;
  config.set("key", "value");

  EXPECT_EQ(config.getString("key"), "value");
  EXPECT_EQ(config.getString("missing", "fallback"), "fallback");

  config.clear();
  EXPECT_EQ(config.getString("key", "fallback"), "fallback");
}

TEST(FoundationConfig, TypedGet) {
  foundation::MapConfig config;
  config.set("port", "8080");
  config.set("enabled", "true");

  EXPECT_EQ(config.getInt("port"), 8080);
  EXPECT_TRUE(config.getBool("enabled"));
  EXPECT_EQ(config.getInt("missing", 42), 42);
  EXPECT_FALSE(config.getBool("missing", false));
}

TEST(FoundationConfig, LoadSimpleKeyValueFile) {
  const auto path = std::filesystem::temp_directory_path() / "appfw_config_test.conf";
  {
    std::ofstream file(path, std::ios::trunc);
    ASSERT_TRUE(file.is_open());
    file << "log.backend=null\nport=9000\n";
  }

  foundation::MapConfig config;
  ASSERT_TRUE(config.loadFromFile(path.string()));
  EXPECT_EQ(config.getString("log.backend"), "null");
  EXPECT_EQ(config.getInt("port"), 9000);

  std::error_code ec;
  std::filesystem::remove(path, ec);
  EXPECT_FALSE(ec);
}
