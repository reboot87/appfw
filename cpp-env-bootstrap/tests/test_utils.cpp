#include <foundation/assert.h>
#include <foundation/format.h>
#include <foundation/id.h>
#include <foundation/path_utils.h>
#include <foundation/result.h>
#include <foundation/scope_guard.h>
#include <foundation/string_utils.h>
#include <foundation/time_utils.h>
#include <gtest/gtest.h>

#include <set>
#include <string>
#include <utility>
#include <vector>

// ===== Result =====
TEST(Result, HoldsValueOrError) {
  appfw::Result<int> ok(42);
  EXPECT_TRUE(ok.ok());
  EXPECT_EQ(ok.value(), 42);
  EXPECT_EQ(ok.value_or(0), 42);

  appfw::Result<int> err(appfw::Error{"boom"});
  EXPECT_FALSE(err.ok());
  EXPECT_EQ(err.error().message, "boom");
  EXPECT_EQ(err.value_or(7), 7);
}

TEST(Result, WorksWithString) {
  appfw::Result<std::string> r(std::string("hello"));
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.value(), "hello");
}

// ===== ScopeGuard =====
TEST(ScopeGuard, RunsOnDestruction) {
  int count = 0;
  {
    auto g = appfw::make_scope_guard([&] { ++count; });
    EXPECT_EQ(count, 0);
  }
  EXPECT_EQ(count, 1);
}

TEST(ScopeGuard, DismissSkipsAction) {
  int count = 0;
  {
    auto g = appfw::make_scope_guard([&] { ++count; });
    g.dismiss();
  }
  EXPECT_EQ(count, 0);
}

TEST(ScopeGuard, MoveTransfersOwnershipOnce) {
  int count = 0;
  {
    auto g1 = appfw::make_scope_guard([&] { ++count; });
    auto g2 = std::move(g1); // g1 不再触发
  }
  EXPECT_EQ(count, 1);
}

// ===== string_utils =====
TEST(StringUtils, SplitJoin) {
  EXPECT_EQ(appfw::split("a,b,c", ','), (std::vector<std::string>{"a", "b", "c"}));
  EXPECT_EQ(appfw::split("a,,b", ','), (std::vector<std::string>{"a", "", "b"}));
  EXPECT_EQ(appfw::join({"a", "b", "c"}, ","), "a,b,c");
  EXPECT_EQ(appfw::join({}, ","), "");
}

TEST(StringUtils, TrimAndCase) {
  EXPECT_EQ(appfw::trim("  x  "), "x");
  EXPECT_EQ(appfw::trim_start("  x  "), "x  ");
  EXPECT_EQ(appfw::trim_end("  x  "), "  x");
  EXPECT_EQ(appfw::trim("   "), "");
  EXPECT_EQ(appfw::to_lower("AbC"), "abc");
  EXPECT_EQ(appfw::to_upper("AbC"), "ABC");
}

TEST(StringUtils, Predicates) {
  EXPECT_TRUE(appfw::starts_with("hello.log", "hello"));
  EXPECT_TRUE(appfw::ends_with("hello.log", ".log"));
  EXPECT_TRUE(appfw::contains("hello", "ell"));
  EXPECT_FALSE(appfw::starts_with("hello", "world"));
  EXPECT_FALSE(appfw::ends_with("hello", ".log"));
  EXPECT_FALSE(appfw::contains("hello", "xyz"));
}

// ===== path_utils =====
TEST(PathUtils, Basics) {
  EXPECT_EQ(appfw::pathExtension("x/y.log"), ".log");
  EXPECT_EQ(appfw::pathFilename("x/y.log"), "y.log");
  EXPECT_EQ(appfw::pathFilename(appfw::pathParent("x/y.log")), "x");
  EXPECT_EQ(appfw::pathFilename(appfw::pathJoin("a", "b")), "b");
  EXPECT_EQ(appfw::pathFilename(appfw::pathNormalize("a/./b/../c")), "c");
}

// ===== id =====
TEST(Id, UuidV4ShapeAndUniqueness) {
  const auto u = appfw::newUuid();
  ASSERT_EQ(u.size(), 36u);
  EXPECT_EQ(u[8], '-');
  EXPECT_EQ(u[13], '-');
  EXPECT_EQ(u[14], '4'); // version
  EXPECT_EQ(u[18], '-');
  EXPECT_EQ(u[23], '-');
  EXPECT_TRUE(u[19] == '8' || u[19] == '9' || u[19] == 'a' || u[19] == 'b');

  std::set<std::string> seen;
  for (int i = 0; i < 1000; ++i) seen.insert(appfw::newUuid());
  EXPECT_EQ(seen.size(), 1000u);
}

// ===== time_utils =====
TEST(TimeUtils, EpochAndRoundTrip) {
  std::int64_t ms = -1;
  ASSERT_TRUE(appfw::parseIso8601("1970-01-01T00:00:00Z", ms));
  EXPECT_EQ(ms, 0);

  ASSERT_TRUE(appfw::parseIso8601("1970-01-01T00:00:01.500Z", ms));
  EXPECT_EQ(ms, 1500);

  EXPECT_EQ(appfw::formatIso8601Utc(0), "1970-01-01T00:00:00.000Z");
  EXPECT_EQ(appfw::formatIso8601Utc(1500), "1970-01-01T00:00:01.500Z");

  const std::int64_t now = appfw::nowMillis();
  EXPECT_GT(now, 0);
  std::int64_t back = 0;
  ASSERT_TRUE(appfw::parseIso8601(appfw::formatIso8601Utc(now), back));
  EXPECT_EQ(back, now);
}

TEST(TimeUtils, RejectsMalformed) {
  std::int64_t ms = 0;
  EXPECT_FALSE(appfw::parseIso8601("not a time", ms));
  EXPECT_FALSE(appfw::parseIso8601("2024-13-01T00:00:00Z", ms)); // 月份 13
  EXPECT_FALSE(appfw::parseIso8601("1970-01-01T00:00:00", ms));  // 缺 Z
}

// ===== assert =====
TEST(Assert, PassingConditionIsNoOp) {
  EXPECT_NO_THROW(APPFW_ASSERT(true));
  EXPECT_NO_THROW(APPFW_ASSERT_MSG(1 == 1, "equal"));
}

// ===== format =====
TEST(Format, PlainAndPlaceholders) {
  EXPECT_EQ(appfw::format("hello"), "hello");
  EXPECT_EQ(appfw::format("a={}", 5), "a=5");
  EXPECT_EQ(appfw::format("{}-{}", "x", "y"), "x-y");
  EXPECT_EQ(appfw::format("v={} pi={:.2f}", 1, 3.14159), "v=1 pi=3.14");
}

TEST(Format, NumericSpecs) {
  EXPECT_EQ(appfw::format("{:.2f}", 3.14159), "3.14");
  EXPECT_EQ(appfw::format("{:.0f}", 3.7), "4");
  EXPECT_EQ(appfw::format("{:04x}", 255), "00ff");
  EXPECT_EQ(appfw::format("{:x}", 255), "ff");
}
