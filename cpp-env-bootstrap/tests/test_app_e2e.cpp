// V3-6: 真实 app.exe 子进程端到端测试。
// 用 foundation/process.h 的 runProcess 拉起真实 app.exe，断言退出码与输出，
// 覆盖在测试进程内调用 runApplication 无法验证的 CLI 分发 / 插件加载 / 日志链路。
//
// 仅在 APPFW_USE_NLOHMANN 且 BUILD_PLUGIN_NETWORK 时注册（需要清单解析 + 真实插件）。
#include <foundation/process.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef APPFW_APP_PATH
#error "APPFW_APP_PATH must be defined to locate the app executable"
#endif

#ifndef APPFW_PLUGIN_NETWORK_DLL
#error "APPFW_PLUGIN_NETWORK_DLL must be defined to locate the network plugin DLL"
#endif

namespace fs = std::filesystem;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

std::string combined(const appfw::ProcessResult& r) {
  return r.standardOutput + r.standardError;
}

// 拉起 app.exe；可选在 workingDir 写 app.conf。
appfw::Result<appfw::ProcessResult> runApp(
    const std::vector<std::string>& args,
    const fs::path& workingDir = {},
    const std::string& confContent = {}) {
  if (!workingDir.empty() && !confContent.empty()) {
    std::ofstream(workingDir / "app.conf") << confContent;
  }
  appfw::ProcessOptions opts;
  opts.executable = APPFW_APP_PATH;
  opts.arguments = args;
  if (!workingDir.empty()) opts.workingDirectory = workingDir.string();
  return appfw::runProcess(opts, 15000);
}

}  // namespace

TEST(AppE2E, VersionReportsApi2) {
  auto res = runApp({"version"});
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_EQ(res.value().exitCode, 0);
  EXPECT_TRUE(contains(combined(res.value()), "Plugin API version: 2"));
}

TEST(AppE2E, ListPluginsShowsNetworkApi2) {
  auto res = runApp({"list-plugins"});
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_EQ(res.value().exitCode, 0);
  const auto out = combined(res.value());
  EXPECT_TRUE(contains(out, "network")) << out;
  EXPECT_TRUE(contains(out, "(api 2)")) << out;
}

TEST(AppE2E, ListPluginsShowsMultiEntryManifestAndSchema) {
  fs::path tmp = fs::temp_directory_path() / "appfw-list-multi-e2e";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << ec.message();
  std::ofstream(tmp / "multi_plugin.json")
      << "{\n"
         "  \"schema_version\": 1,\n"
         "  \"plugins\": [\n"
         "    {\"name\":\"multi_a\",\"version\":\"1.0.0\",\"api_version\":2},\n"
         "    {\"name\":\"multi_b\",\"version\":\"1.0.0\",\"api_version\":2}\n"
         "  ]\n"
         "}\n";

  auto res = runApp({"list-plugins", "--plugin-dir", tmp.string()});
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_EQ(res.value().exitCode, 0);
  const auto out = combined(res.value());
  EXPECT_TRUE(contains(out, "multi_a")) << out;
  EXPECT_TRUE(contains(out, "multi_b")) << out;
  EXPECT_TRUE(contains(out, "(schema 1)")) << out;

  fs::remove_all(tmp, ec);
}

TEST(AppE2E, RunExecutesFullLifecycle) {
  auto res = runApp({"run"});
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_EQ(res.value().exitCode, 0);
  const auto out = combined(res.value());
  EXPECT_TRUE(contains(out, "network_plugin")) << out;
  EXPECT_TRUE(contains(out, "[network] plugin loaded")) << out;
  EXPECT_TRUE(contains(out, "shutdown phase")) << out;
  EXPECT_TRUE(contains(out, "destroy phase")) << out;
  EXPECT_TRUE(contains(out, "plugins cleared")) << out;
}

TEST(AppE2E, RejectsV1Manifest) {
  fs::path tmp = fs::temp_directory_path() / "appfw-v1-reject-e2e";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << ec.message();

  const fs::path netDll = APPFW_PLUGIN_NETWORK_DLL;
  ASSERT_TRUE(fs::exists(netDll, ec)) << "network plugin DLL not found: " << netDll;
  fs::copy(netDll, tmp / netDll.filename(), fs::copy_options::overwrite_existing, ec);
  ASSERT_FALSE(ec) << "copy dll failed: " << ec.message();

  std::ofstream(tmp / "network_plugin.json")
      << "{\n"
         "  \"schema_version\": 1,\n"
         "  \"name\": \"network\",\n"
         "  \"version\": \"1.0.0\",\n"
         "  \"api_version\": 1,\n"
         "  \"dependencies\": [],\n"
         "  \"provides\": [],\n"
         "  \"requires\": []\n"
         "}\n";

  auto res = runApp({"run"}, tmp, "plugin.dir=" + tmp.string() + "\n");
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_EQ(res.value().exitCode, 0);
  const auto out = combined(res.value());
  EXPECT_TRUE(contains(out, "api_version mismatch")) << out;
  EXPECT_TRUE(contains(out, "manifest=1, host=2")) << out;
  EXPECT_FALSE(contains(out, "[network] plugin loaded")) << out;

  fs::remove_all(tmp, ec);
}

TEST(AppE2E, UnknownCommandExits2) {
  auto res = runApp({"bogus"});
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_EQ(res.value().exitCode, 2);
}
