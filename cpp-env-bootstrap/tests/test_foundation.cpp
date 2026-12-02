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
  appfw::NullLogger nullLogger;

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
  appfw::StdoutLogger stdoutLogger;
  auto scoped = stdoutLogger.withContext("test");
  EXPECT_NE(scoped, nullptr);

  appfw::NullLogger nullLogger;
  EXPECT_NE(nullLogger.withContext("test"), nullptr);
}

TEST(FoundationLogScope, RoutesToScopeAndFallsBackToNull) {
  appfw::logInfo("before scope");  // 无作用域：走 NullLogger，不崩
  EXPECT_NO_THROW(appfw::logError("still safe"));

  CapturingLogger capture;
  {
    appfw::ScopedLogger scope(capture);
    appfw::logInfo("scoped message");
  }

  ASSERT_EQ(capture.entries().size(), 1u);
  EXPECT_EQ(capture.entries()[0].level, "INFO");
  EXPECT_EQ(capture.entries()[0].message, "scoped message");

  appfw::logInfo("after scope");  // 作用域结束：不再进入 capture
  EXPECT_EQ(capture.entries().size(), 1u);
}

TEST(FoundationConfig, SetGetAndDefaults) {
  appfw::MapConfig config;
  config.set("key", "value");

  EXPECT_EQ(config.getString("key"), "value");
  EXPECT_EQ(config.getString("missing", "fallback"), "fallback");

  config.clear();
  EXPECT_EQ(config.getString("key", "fallback"), "fallback");
}

TEST(FoundationConfig, TypedGet) {
  appfw::MapConfig config;
  config.set("port", "8080");
  config.set("enabled", "true");

  EXPECT_EQ(config.getInt("port"), 8080);
  EXPECT_TRUE(config.getBool("enabled"));
  EXPECT_EQ(config.getInt("missing", 42), 42);
  EXPECT_FALSE(config.getBool("missing", false));
}

TEST(FoundationConfig, TypedGetRejectsMalformedValues) {
  appfw::MapConfig config;

  // 尾随垃圾不再被 std::stoi 静默截断成 8080
  config.set("port", "8080abc");
  EXPECT_EQ(config.getInt("port", -1), -1);

  // 布尔大小写不敏感
  config.set("a", "TRUE");
  config.set("b", "Yes");
  config.set("c", "ON");
  EXPECT_TRUE(config.getBool("a"));
  EXPECT_TRUE(config.getBool("b"));
  EXPECT_TRUE(config.getBool("c"));

  // 无法识别的值回退默认值（旧实现忽略 def=true，固定返回 false）
  config.set("weird", "maybe");
  EXPECT_TRUE(config.getBool("weird", true));
  EXPECT_FALSE(config.getBool("weird", false));

  config.set("off", "0");
  EXPECT_FALSE(config.getBool("off", true));
}

TEST(FoundationConfig, LoadStripsWhitespaceCrlfAndComments) {
  const auto path = std::filesystem::temp_directory_path() / "appfw_config_crlf.conf";
  {
    // 用 binary 写，模拟在 Linux 上读取一个 CRLF 文件（不会被文本模式转换）
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(file.is_open());
    file << "# comment line\r\n";
    file << "; another comment\r\n";
    file << "  plugin.dir  =  plugins  \r\n";
    file << "port = 9000\r\n";
  }

  appfw::MapConfig config;
  ASSERT_TRUE(config.loadFromFile(path.string()));
  // 若没去掉 '\r' 和两侧空白，这里会得到 "plugins\r" 之类的错误值
  EXPECT_EQ(config.getString("plugin.dir"), "plugins");
  EXPECT_EQ(config.getInt("port"), 9000);

  std::error_code ec;
  std::filesystem::remove(path, ec);
  EXPECT_FALSE(ec);
}

TEST(FoundationConfig, LoadSimpleKeyValueFile) {
  const auto path = std::filesystem::temp_directory_path() / "appfw_config_test.conf";
  {
    std::ofstream file(path, std::ios::trunc);
    ASSERT_TRUE(file.is_open());
    file << "log.backend=null\nport=9000\n";
  }

  appfw::MapConfig config;
  ASSERT_TRUE(config.loadFromFile(path.string()));
  EXPECT_EQ(config.getString("log.backend"), "null");
  EXPECT_EQ(config.getInt("port"), 9000);

  std::error_code ec;
  std::filesystem::remove(path, ec);
  EXPECT_FALSE(ec);
}
