#include <foundation/json.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

// 注意：测试只写 appfw::json，不直接引用第三方 JSON 库，遵守"第三方仅 foundation"约束。
namespace {
inline std::filesystem::path tempPath(const std::string& name) {
  return std::filesystem::temp_directory_path() / name;
}
} // namespace

#ifdef APPFW_HAS_NLOHMANN

TEST(Json, ParseAndAccess) {
  auto j = appfw::json::parse(R"({"a":1,"b":[1,2,3],"s":"x"})");
  EXPECT_EQ(j["a"], 1);
  EXPECT_EQ(j["b"].size(), 3u);
  EXPECT_EQ(j["s"], "x");
  EXPECT_EQ(appfw::json::parse("[1,2]").dump(), "[1,2]");
}

TEST(Json, FileRoundTrip) {
  const auto p = tempPath("appfw_case.json");
  appfw::json j;
  j["name"] = "case";
  j["count"] = 3;
  ASSERT_TRUE(appfw::jsonToFile(p.string(), j));
  auto r = appfw::jsonFromFile(p.string());
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.value()["name"], "case");
  EXPECT_EQ(r.value()["count"], 3);
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(Json, MissingFileReturnsError) {
  auto r = appfw::jsonFromFile(tempPath("appfw_no_such.json").string());
  EXPECT_FALSE(r.ok());
  EXPECT_FALSE(r.error().message.empty());
}

TEST(Json, ParseErrorReturnsError) {
  const auto p = tempPath("appfw_bad.json");
  {
    std::ofstream out(p, std::ios::trunc);
    out << "{not json";
  }
  auto r = appfw::jsonFromFile(p.string());
  EXPECT_FALSE(r.ok());
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

#else

TEST(Json, StubDisabledReturnsError) {
  auto r = appfw::jsonFromFile("whatever");
  EXPECT_FALSE(r.ok());
}

#endif
