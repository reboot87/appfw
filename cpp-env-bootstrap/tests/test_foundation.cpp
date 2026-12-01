#include <foundation/config.h>
#include <foundation/log.h>
#include <gtest/gtest.h>

TEST(FoundationLog, AlwaysAvailable) {
  // 基础库日志永远可用，不需要任何插件或服务注册
  EXPECT_NO_THROW(foundation::log::info("test message"));
  EXPECT_NO_THROW(foundation::log::error("test error"));
}

TEST(FoundationLog, LevelAndContext) {
  foundation::log::setLevel(foundation::log::Level::Warn);
  EXPECT_EQ(foundation::log::level(), foundation::log::Level::Warn);
  foundation::log::setContext("test-plugin");
  EXPECT_NO_THROW(foundation::log::warn("with context"));
  foundation::log::clearContext();
  foundation::log::setLevel(foundation::log::Level::Debug);
}

TEST(FoundationConfig, SetGet) {
  foundation::config::clear();
  foundation::config::set("key", "value");
  EXPECT_EQ(foundation::config::getString("key"), "value");
  EXPECT_EQ(foundation::config::getString("missing", "fallback"), "fallback");
}

TEST(FoundationConfig, TypedGet) {
  foundation::config::clear();
  foundation::config::set("port", "8080");
  foundation::config::set("enabled", "true");
  EXPECT_EQ(foundation::config::getInt("port"), 8080);
  EXPECT_TRUE(foundation::config::getBool("enabled"));
  EXPECT_EQ(foundation::config::getInt("missing", 42), 42);
}
