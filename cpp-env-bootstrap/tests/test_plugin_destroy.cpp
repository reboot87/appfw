// V3-5: 端到端验证 foreground 运行中收到停止请求后，
// 完整执行 init → shutdown → destroy 全生命周期，且 destroy 逆序。
#include <core/application.h>
#include <core/stop_token.h>
#include <foundation/config.h>
#include <foundation/log.h>
#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifndef APPFW_FAKE_PLUGIN_DIR
#error "APPFW_FAKE_PLUGIN_DIR must be defined to locate built fake plugin DLLs"
#endif

namespace fs = std::filesystem;

static std::vector<std::string> readNonEmptyLines(const std::string& path) {
  std::vector<std::string> out;
  std::ifstream f(path);
  std::string line;
  while (std::getline(f, line)) {
    if (!line.empty()) out.push_back(line);
  }
  return out;
}

static size_t indexOf(const std::vector<std::string>& v, const std::string& needle) {
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] == needle) return i;
  }
  return std::string::npos;
}

static bool isPluginExt(const std::string& ext) {
  return ext == ".dll" || ext == ".so" || ext == ".dylib";
}

static fs::path findPluginFile(const fs::path& dir, const std::string& base, bool manifest) {
  std::error_code ec;
  for (auto& e : fs::directory_iterator(dir, ec)) {
    std::error_code eec;
    if (!e.is_regular_file(eec)) continue;
    const fs::path p = e.path();
    const std::string ext = p.extension().string();
    if (manifest ? (ext != ".json") : !isPluginExt(ext)) continue;
    std::string stem = p.stem().string();
    if (stem.size() > 3 && stem.compare(0, 3, "lib") == 0) stem = stem.substr(3);
    if (stem == base) return p;
  }
  return {};
}

static bool fileHasAll(const std::string& path, const std::vector<std::string>& needles) {
  const auto lines = readNonEmptyLines(path);
  for (const auto& n : needles) {
    if (indexOf(lines, n) == std::string::npos) return false;
  }
  return true;
}

TEST(PluginDestroy, ForegroundStopTriggersFullLifecycle) {
  appfw::resetStopForTesting();  // 清理同进程前序用例可能留下的标志

  fs::path tmp = fs::temp_directory_path() / "appfw_destroy_test";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  ASSERT_FALSE(ec) << "clean temp dir failed: " << ec.message();
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << "create temp dir failed: " << ec.message();

  const fs::path src = APPFW_FAKE_PLUGIN_DIR;
  for (const char* base : {"alpha_plugin", "beta_plugin"}) {
    const fs::path dll = findPluginFile(src, base, /*manifest=*/false);
    ASSERT_FALSE(dll.empty()) << "fake plugin DLL not found for " << base;
    const fs::path manifest = findPluginFile(src, base, /*manifest=*/true);
    ASSERT_FALSE(manifest.empty()) << "fake plugin manifest not found for " << base;
    fs::copy(dll, tmp / dll.filename(), fs::copy_options::overwrite_existing, ec);
    ASSERT_FALSE(ec) << "copy dll failed: " << dll.string();
    fs::copy(manifest, tmp / manifest.filename(), fs::copy_options::overwrite_existing, ec);
    ASSERT_FALSE(ec) << "copy manifest failed: " << manifest.string();
  }

  appfw::MapConfig config;
  config.set("plugin.dir", tmp.string());
  const std::string order_file = (tmp / "order.txt").string();
  config.set("test.order_file", order_file);

  appfw::NullLogger log;

  // 另起线程：等两个插件都初始化（app 进入运行阶段）后请求停止。
  std::atomic<bool> ready_seen{false};
  std::thread stopper([&] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
      if (fileHasAll(order_file, {"alpha:init", "beta:init"})) {
        ready_seen = true;
        appfw::requestStop();
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // 超时兜底：仍然请求停止，避免主线程挂死。
    appfw::requestStop();
  });

  char prog[] = "app";
  char cmd[] = "run";
  char fg[] = "--foreground";
  char* argv[] = {prog, cmd, fg, nullptr};
  const int rc = appfw::runApplication(3, argv, log, config);
  stopper.join();

  EXPECT_TRUE(ready_seen) << "app never reached running phase";
  EXPECT_EQ(rc, 0);
  EXPECT_TRUE(appfw::isStopRequested());

  const auto lines = readNonEmptyLines(order_file);
  ASSERT_EQ(lines.size(), 6u) << "expected 6 lifecycle markers";
  const size_t aInit = indexOf(lines, "alpha:init");
  const size_t bInit = indexOf(lines, "beta:init");
  const size_t aShut = indexOf(lines, "alpha:shutdown");
  const size_t bShut = indexOf(lines, "beta:shutdown");
  const size_t aDestroy = indexOf(lines, "alpha:destroy");
  const size_t bDestroy = indexOf(lines, "beta:destroy");
  EXPECT_NE(aInit, std::string::npos); EXPECT_NE(bInit, std::string::npos);
  EXPECT_NE(aShut, std::string::npos); EXPECT_NE(bShut, std::string::npos);
  EXPECT_NE(aDestroy, std::string::npos); EXPECT_NE(bDestroy, std::string::npos);
  EXPECT_LT(aInit, bInit);      // 初始化正序
  EXPECT_LT(bShut, aShut);      // shutdown 逆序
  EXPECT_LT(bDestroy, aDestroy);// destroy 逆序
  EXPECT_LT(aShut, aDestroy);   // destroy 在 shutdown 之后
  EXPECT_LT(bShut, bDestroy);

  appfw::resetStopForTesting();  // 恢复，避免污染同进程后续用例
  fs::remove_all(tmp, ec);
}
