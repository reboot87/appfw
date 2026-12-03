#include <foundation/plugin_manifest.h>
#include <gtest/gtest.h>
#include <string>
#include <vector>

using appfw::parsePluginManifest;

#ifdef APPFW_HAS_NLOHMANN

TEST(PluginManifest, ParsesValidManifest) {
  const char* text = R"({
    "schema_version": 1,
    "name": "network",
    "version": "1.0.0",
    "api_version": 1,
    "description": "demo plugin",
    "dependencies": ["core"],
    "provides": ["rpc:net.request"],
    "requires": ["service:core.event_bus"]
  })";
  auto r = parsePluginManifest(text);
  ASSERT_TRUE(r.ok());
  const auto& m = r.value();
  EXPECT_EQ(m.name, "network");
  EXPECT_EQ(m.version, "1.0.0");
  ASSERT_TRUE(m.api_version.has_value());
  EXPECT_EQ(*m.api_version, 1);
  EXPECT_EQ(m.description, "demo plugin");
  EXPECT_EQ(m.dependencies, std::vector<std::string>({"core"}));
  EXPECT_EQ(m.provides, std::vector<std::string>({"rpc:net.request"}));
  EXPECT_EQ(m.requires_, std::vector<std::string>({"service:core.event_bus"}));
}

TEST(PluginManifest, OptionalFieldsDefaultWhenAbsent) {
  auto r = parsePluginManifest(R"({"name":"a","version":"2"})");
  ASSERT_TRUE(r.ok());
  EXPECT_FALSE(r.value().api_version.has_value());
  EXPECT_TRUE(r.value().description.empty());
  EXPECT_TRUE(r.value().dependencies.empty());
  EXPECT_TRUE(r.value().provides.empty());
  EXPECT_TRUE(r.value().requires_.empty());
}

TEST(PluginManifest, MissingNameIsError) {
  EXPECT_FALSE(parsePluginManifest(R"({"version":"1"})").ok());
}

TEST(PluginManifest, MissingVersionIsError) {
  EXPECT_FALSE(parsePluginManifest(R"({"name":"a"})").ok());
}

TEST(PluginManifest, EmptyNameIsError) {
  EXPECT_FALSE(parsePluginManifest(R"({"name":"","version":"1"})").ok());
}

TEST(PluginManifest, InvalidJsonIsError) {
  EXPECT_FALSE(parsePluginManifest("{not json").ok());
}

TEST(PluginManifest, NonObjectRootIsError) {
  EXPECT_FALSE(parsePluginManifest("[1,2]").ok());
  EXPECT_FALSE(parsePluginManifest("\"just a string\"").ok());
}

TEST(PluginManifest, NonStringArrayElementsAreIgnored) {
  auto r = parsePluginManifest(
      R"({"name":"a","version":"1","dependencies":["x",5,"y",true]})");
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.value().dependencies, std::vector<std::string>({"x", "y"}));
}

#else

TEST(PluginManifest, StubReturnsErrorWithoutNlohmann) {
  auto r = parsePluginManifest("{}");
  EXPECT_FALSE(r.ok());
}

#endif
