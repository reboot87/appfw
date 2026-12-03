#include <core/application.h>
#include <foundation/config.h>
#include <foundation/log.h>
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <string>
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

static bool isPluginExt(const std::string& ext) {
  return ext == ".dll" || ext == ".so" || ext == ".dylib";
}

// 在 dir 里找 base 名（如 "alpha_plugin"）对应的插件文件。
// 兼容 GCC/MinGW/Linux 的 "lib" 前缀：实际产物可能是 libalpha_plugin.dll。
// manifest=true 时找 .json，否则找平台插件动态库（.dll/.so/.dylib）。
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

// 端到端：宿主扫描目录 → 读清单 → 版本协商 → 按 registerFactory 依赖拓扑排序
// → 能力校验 → 按 topo 序初始化。断言 alpha（被依赖）先于 beta 初始化。
TEST(PluginLoadOrder, DependenciesInitializeBeforeDependents) {
  fs::path tmp = fs::temp_directory_path() / "appfw_load_order_test";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  ASSERT_FALSE(ec) << "clean temp dir failed: " << ec.message();
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << "create temp dir failed: " << ec.message();

  const fs::path src = APPFW_FAKE_PLUGIN_DIR;
  for (const char* base : {"alpha_plugin", "beta_plugin"}) {
    const fs::path dll = findPluginFile(src, base, /*manifest=*/false);
    ASSERT_FALSE(dll.empty()) << "fake plugin DLL not found for " << base
                              << " in " << src.string();
    const fs::path manifest = findPluginFile(src, base, /*manifest=*/true);
    ASSERT_FALSE(manifest.empty()) << "fake plugin manifest not found for " << base
                                   << " in " << src.string();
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
  char prog[] = "app";
  char* argv[] = {prog, nullptr};
  const int rc = appfw::runApplication(1, argv, log, config);
  EXPECT_EQ(rc, 0);

  const auto lines = readNonEmptyLines(order_file);
  ASSERT_EQ(lines.size(), 2u) << "expected exactly alpha then beta in order file";
  EXPECT_EQ(lines[0], "alpha");
  EXPECT_EQ(lines[1], "beta");

  fs::remove_all(tmp, ec);
}
