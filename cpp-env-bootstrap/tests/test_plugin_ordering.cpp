#include <foundation/plugin.h>
#include <gtest/gtest.h>
#include <string>
#include <vector>

static size_t indexOf(const std::vector<std::string>& v, const std::string& s) {
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] == s) return i;
  }
  return v.size();
}

// PluginRegistry 是进程级单例；每个测试前后清空，避免互相污染。
class PluginOrderingTest : public ::testing::Test {
protected:
  void SetUp() override { appfw::PluginRegistry::instance().clearAllFactories(); }
  void TearDown() override { appfw::PluginRegistry::instance().clearAllFactories(); }

  void reg(const std::string& name, std::vector<std::string> deps = {}) {
    appfw::PluginRegistry::instance().registerFactory(
        name, "1.0", std::move(deps),
        [] { return std::unique_ptr<appfw::IPlugin>{}; });
  }
};

TEST_F(PluginOrderingTest, EmptyRegistryYieldsEmptyOrder) {
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  EXPECT_TRUE(topo.order.empty());
  EXPECT_TRUE(topo.skipped.empty());
}

TEST_F(PluginOrderingTest, IndependentNodesSortedAlphabetically) {
  reg("zebra");
  reg("apple");
  reg("mango");
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  ASSERT_EQ(topo.order, std::vector<std::string>({"apple", "mango", "zebra"}));
  EXPECT_TRUE(topo.skipped.empty());
}

TEST_F(PluginOrderingTest, LinearChainOrdersDependenciesFirst) {
  reg("a");
  reg("b", {"a"});
  reg("c", {"b"});
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  ASSERT_EQ(topo.order, std::vector<std::string>({"a", "b", "c"}));
  EXPECT_TRUE(topo.skipped.empty());
}

TEST_F(PluginOrderingTest, DiamondRespectsAllDependencies) {
  // d depends on b and c; b and c depend on a
  reg("a");
  reg("b", {"a"});
  reg("c", {"a"});
  reg("d", {"b", "c"});
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  ASSERT_EQ(topo.order.size(), 4u);
  EXPECT_EQ(topo.order[0], "a");
  // b before c (alphabetical tie-break at same level)
  EXPECT_LT(indexOf(topo.order, "b"), indexOf(topo.order, "c"));
  EXPECT_LT(indexOf(topo.order, "b"), indexOf(topo.order, "d"));
  EXPECT_LT(indexOf(topo.order, "c"), indexOf(topo.order, "d"));
  EXPECT_TRUE(topo.skipped.empty());
}

TEST_F(PluginOrderingTest, MissingDependencyIsSkippedWithReason) {
  reg("a", {"nonexistent"});
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  EXPECT_TRUE(topo.order.empty());
  ASSERT_EQ(topo.skipped.size(), 1u);
  EXPECT_EQ(topo.skipped[0].first, "a");
  EXPECT_NE(topo.skipped[0].second.find("missing dependency: nonexistent"), std::string::npos);
}

TEST_F(PluginOrderingTest, MissingDependencyDoesNotBlockUnrelatedPlugins) {
  reg("a", {"nonexistent"});   // blocked
  reg("b");                    // fine
  reg("c", {"b"});             // fine (depends on b, which is present)
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  EXPECT_EQ(topo.order, std::vector<std::string>({"b", "c"}));
  ASSERT_EQ(topo.skipped.size(), 1u);
  EXPECT_EQ(topo.skipped[0].first, "a");
}

TEST_F(PluginOrderingTest, CycleIsDetectedAndSkipped) {
  reg("a", {"b"});
  reg("b", {"a"});
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  EXPECT_TRUE(topo.order.empty());
  ASSERT_EQ(topo.skipped.size(), 2u);
  for (const auto& [name, reason] : topo.skipped) {
    EXPECT_NE(reason.find("cycle"), std::string::npos) << name;
  }
}

TEST_F(PluginOrderingTest, SelfDependencyIsIgnored) {
  reg("a", {"a"});  // self-dep ignored → a should still be ordered
  auto topo = appfw::PluginRegistry::instance().topologicalOrder();
  EXPECT_EQ(topo.order, std::vector<std::string>({"a"}));
  EXPECT_TRUE(topo.skipped.empty());
}

TEST_F(PluginOrderingTest, ResultIsDeterministicAcrossCalls) {
  reg("d", {"a"});
  reg("c", {"a"});
  reg("b", {"a"});
  reg("a");
  auto t1 = appfw::PluginRegistry::instance().topologicalOrder();
  auto t2 = appfw::PluginRegistry::instance().topologicalOrder();
  EXPECT_EQ(t1.order, t2.order);
  ASSERT_EQ(t1.order.size(), 4u);
  EXPECT_EQ(t1.order[0], "a");
  EXPECT_EQ(t1.order, std::vector<std::string>({"a", "b", "c", "d"}));
}
