// V3-6: 真实 app.exe 子进程端到端测试。
// 用 foundation/process.h 的 runProcess 拉起真实 app.exe，断言退出码与输出，
// 覆盖在测试进程内调用 runApplication 无法验证的 CLI 分发 / 插件加载 / 日志链路。
//
// 仅在 APPFW_USE_NLOHMANN 且 BUILD_PLUGIN_NETWORK 时注册（需要清单解析 + 真实插件）。
#include <foundation/process.h>
#include <foundation/id.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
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

// ---- V3-9: 跨进程控制通道 e2e 辅助 ----

bool waitForFile(const fs::path& path, std::chrono::milliseconds timeout) {
  const auto end = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < end) {
    std::error_code ec;
    if (fs::exists(path, ec) && !ec) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

// 断言失败提前返回时也 join 后台线程（runProcess 超时会强杀子进程，join 不挂死）。
struct ThreadJoiner {
  std::thread& t;
  ~ThreadJoiner() { if (t.joinable()) t.join(); }
};

// 唯一 endpoint + pidfile 写入 app.conf，避免与默认 app-control 及并行测试冲突。
std::string controlConf(const std::string& endpoint, const fs::path& pidfile) {
  return "app.control.endpoint=" + endpoint + "\n" +
         "app.control.pidfile=" + pidfile.generic_string() + "\n";
}

// 后台线程跑 app run --foreground；pidfile 出现即控制通道就绪。
struct ForegroundApp {
  std::atomic<int> exit{-99};
  std::string out;
  std::thread thread;
  ForegroundApp(const fs::path& workingDir) {
    thread = std::thread([this, workingDir] {
      appfw::ProcessOptions opts;
      opts.executable = APPFW_APP_PATH;
      opts.arguments = {"run", "--foreground"};
      opts.workingDirectory = workingDir.string();
      auto res = appfw::runProcess(opts, 30000);
      if (res.ok()) {
        exit = res.value().exitCode;
        out = res.value().standardOutput + res.value().standardError;
      }
    });
  }
};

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

// ---- V3-9: 跨进程 app stop / app status ----

TEST(AppE2E, ForegroundControlStatusAndStop) {
  fs::path tmp = fs::temp_directory_path() / "appfw-control-e2e";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << ec.message();

  const std::string endpoint = "e2e-control-" + appfw::newUuid();
  const fs::path pidfile = tmp / "control.pid";
  std::ofstream(tmp / "app.conf") << controlConf(endpoint, pidfile);

  ForegroundApp fg(tmp);
  ThreadJoiner joiner{fg.thread};

  ASSERT_TRUE(waitForFile(pidfile, std::chrono::milliseconds(10000)))
      << "control channel never became ready (pidfile not created)";

  // 运行中：status 返回 pid 与已加载插件（network 由默认 plugin.dir 加载）
  auto st = runApp({"status"}, tmp);
  ASSERT_TRUE(st.ok()) << st.error().message;
  EXPECT_EQ(st.value().exitCode, 0);
  const auto stOut = combined(st.value());
  EXPECT_TRUE(contains(stOut, "pid:")) << stOut;
  EXPECT_TRUE(contains(stOut, "plugins:")) << stOut;
  EXPECT_TRUE(contains(stOut, "network")) << stOut;

  // stop → 对端 requestStop → 前台优雅走完 shutdown/destroy 退出 0
  auto sp = runApp({"stop"}, tmp);
  ASSERT_TRUE(sp.ok()) << sp.error().message;
  EXPECT_EQ(sp.value().exitCode, 0);
  EXPECT_TRUE(contains(combined(sp.value()), "stopped instance pid"))
      << combined(sp.value());

  fg.thread.join();
  EXPECT_EQ(fg.exit.load(), 0) << fg.out;
  EXPECT_TRUE(contains(fg.out, "shutdown phase")) << fg.out;
  EXPECT_TRUE(contains(fg.out, "destroy phase")) << fg.out;
  EXPECT_TRUE(contains(fg.out, "plugins cleared")) << fg.out;
  EXPECT_FALSE(fs::exists(pidfile, ec)) << "pidfile should be removed after clean exit";

  fs::remove_all(tmp, ec);
}

TEST(AppE2E, SecondForegroundInstanceRejected) {
  fs::path tmp = fs::temp_directory_path() / "appfw-control-single-e2e";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << ec.message();

  const std::string endpoint = "e2e-single-" + appfw::newUuid();
  const fs::path pidfile = tmp / "control.pid";
  std::ofstream(tmp / "app.conf") << controlConf(endpoint, pidfile);

  ForegroundApp fg(tmp);
  ThreadJoiner joiner{fg.thread};
  ASSERT_TRUE(waitForFile(pidfile, std::chrono::milliseconds(10000)))
      << "first instance never became ready";

  // 第二个 foreground 实例：退出 1 + already running，且不加载任何插件
  auto second = runApp({"run", "--foreground"}, tmp);
  ASSERT_TRUE(second.ok()) << second.error().message;
  EXPECT_EQ(second.value().exitCode, 1);
  const auto secondOut = combined(second.value());
  EXPECT_TRUE(contains(secondOut, "already running")) << secondOut;
  EXPECT_FALSE(contains(secondOut, "plugin loaded")) << secondOut;

  auto sp = runApp({"stop"}, tmp);
  ASSERT_TRUE(sp.ok());
  EXPECT_EQ(sp.value().exitCode, 0);
  fg.thread.join();
  EXPECT_EQ(fg.exit.load(), 0) << fg.out;

  fs::remove_all(tmp, ec);
}

TEST(AppE2E, StatusStopWithoutInstance) {
  fs::path tmp = fs::temp_directory_path() / "appfw-control-none-e2e";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << ec.message();

  const std::string endpoint = "e2e-none-" + appfw::newUuid();
  std::ofstream(tmp / "app.conf") << controlConf(endpoint, tmp / "control.pid");

  auto st = runApp({"status"}, tmp);
  ASSERT_TRUE(st.ok()) << st.error().message;
  EXPECT_EQ(st.value().exitCode, 0);
  EXPECT_TRUE(contains(combined(st.value()), "no running instance"))
      << combined(st.value());

  auto sp = runApp({"stop"}, tmp);
  ASSERT_TRUE(sp.ok()) << sp.error().message;
  EXPECT_EQ(sp.value().exitCode, 0);
  EXPECT_TRUE(contains(combined(sp.value()), "no running instance"))
      << combined(sp.value());

  fs::remove_all(tmp, ec);
}
