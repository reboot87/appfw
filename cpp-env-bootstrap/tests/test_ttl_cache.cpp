#include <foundation/ttl_cache.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

TEST(TtlCache, PutGetBasic) {
  appfw::TtlLruCache<std::string, int> cache(8, 10s);
  cache.put("a", 1);
  cache.put("b", 2);
  EXPECT_TRUE(cache.contains("a"));
  EXPECT_TRUE(cache.contains("b"));
  auto a = cache.get("a");
  ASSERT_TRUE(a.has_value());
  EXPECT_EQ(*a, 1);
  EXPECT_FALSE(cache.get("missing").has_value());
}

TEST(TtlCache, ExpiryAfterTtl) {
  appfw::TtlLruCache<std::string, int> cache(8, 50ms);
  cache.put("k", 42);
  EXPECT_TRUE(cache.get("k").has_value());
  std::this_thread::sleep_for(100ms);
  EXPECT_FALSE(cache.get("k").has_value());
  EXPECT_FALSE(cache.contains("k"));
  EXPECT_EQ(cache.size(), 0u);  // 惰性清除后 size 归零
}

TEST(TtlCache, LruEvictionOnCapacity) {
  appfw::TtlLruCache<std::string, int> cache(2, 10s);
  cache.put("a", 1);
  cache.put("b", 2);
  cache.put("c", 3);  // 超容量，淘汰最久未用的 a
  EXPECT_FALSE(cache.get("a").has_value());
  EXPECT_TRUE(cache.get("b").has_value());
  EXPECT_TRUE(cache.get("c").has_value());
  EXPECT_EQ(cache.size(), 2u);
}

TEST(TtlCache, GetRefreshesRecency) {
  appfw::TtlLruCache<std::string, int> cache(2, 10s);
  cache.put("a", 1);
  cache.put("b", 2);
  cache.get("a");  // a 提升为最近使用，b 变为最久未用
  cache.put("c", 3);  // 应淘汰 b 而非 a
  EXPECT_TRUE(cache.get("a").has_value());
  EXPECT_FALSE(cache.get("b").has_value());
  EXPECT_TRUE(cache.get("c").has_value());
}

TEST(TtlCache, PutUpdatesExistingValue) {
  appfw::TtlLruCache<std::string, int> cache(2, 10s);
  cache.put("a", 1);
  cache.put("a", 11);
  auto v = cache.get("a");
  ASSERT_TRUE(v.has_value());
  EXPECT_EQ(*v, 11);
  EXPECT_EQ(cache.size(), 1u);
}

TEST(TtlCache, PerEntryTtlOverride) {
  appfw::TtlLruCache<std::string, int> cache(8, 50ms);
  cache.put("short", 1);
  cache.put("long", 2, 300ms);
  std::this_thread::sleep_for(100ms);
  EXPECT_FALSE(cache.get("short").has_value());
  auto v = cache.get("long");
  ASSERT_TRUE(v.has_value());
  EXPECT_EQ(*v, 2);
}

TEST(TtlCache, RemoveAndClear) {
  appfw::TtlLruCache<std::string, int> cache(8, 10s);
  cache.put("a", 1);
  cache.put("b", 2);
  EXPECT_TRUE(cache.remove("a"));
  EXPECT_FALSE(cache.remove("a"));
  EXPECT_FALSE(cache.contains("a"));
  EXPECT_EQ(cache.size(), 1u);
  cache.clear();
  EXPECT_EQ(cache.size(), 0u);
  EXPECT_FALSE(cache.contains("b"));
}

TEST(TtlCache, ZeroCapacityNeverStores) {
  appfw::TtlLruCache<std::string, int> cache(0, 10s);
  cache.put("a", 1);
  EXPECT_FALSE(cache.get("a").has_value());
  EXPECT_EQ(cache.size(), 0u);
}

TEST(TtlCache, ConcurrentAccessDoesNotCrash) {
  appfw::TtlLruCache<int, int> cache(64, 10s);
  constexpr int kThreads = 4;
  constexpr int kPerThread = 500;
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&cache, t]() {
      for (int i = 0; i < kPerThread; ++i) {
        const int key = t * 1000 + i;
        cache.put(key, i);
        cache.get(key);
        if (i % 7 == 0) cache.remove(key);
      }
    });
  }
  for (auto& th : threads) th.join();
  EXPECT_LE(cache.size(), 64u);
}
