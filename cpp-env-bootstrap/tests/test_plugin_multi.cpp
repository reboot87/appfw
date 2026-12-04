// V3-8: 一 DLL 多插件 + 数组清单端到端。
// 一个 multi_plugin.dll 注册 multi_a / multi_b 两个插件（multi_b 依赖 multi_a），
// 配 multi_plugin.json（plugins 数组），验证：
//   1. 两条目均初始化，multi_a 先于 multi_b，shutdown/destroy 逆序；
//   2. 清单中 multi_b 的 api_version 不匹配时，只跳过 multi_b，multi_a 照常初始化。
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

static size_t indexOf(const std::vector<std::string>& v, const std::string& needle) {
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] == needle) return i;
  }
  return std::string::npos;
}

static bool containsLine(const std::vector<std::string>& v, const std::string& prefix) {
  for (const auto& l : v) {
    if (l.rfind(prefix, 0) == 0) return true;
  }
  return false;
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

static int runAppInDir(const fs::path& pluginDir, const std::string& orderFile) {
  appfw::MapConfig config;
  config.set("plugin.dir", pluginDir.string());
  config.set("test.order_file", orderFile);
  appfw::NullLogger log;
  char prog[] = "app";
  char* argv[] = {prog, nullptr};
  return appfw::runApplication(1, argv, log, config);
}

TEST(PluginMulti, BothEntriesInitializeInDependencyOrder) {
  fs::path tmp = fs::temp_directory_path() / "appfw_multi_test";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  ASSERT_FALSE(ec) << "clean temp dir failed: " << ec.message();
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << "create temp dir failed: " << ec.message();

  const fs::path src = APPFW_FAKE_PLUGIN_DIR;
  const fs::path dll = findPluginFile(src, "multi_plugin", /*manifest=*/false);
  ASSERT_FALSE(dll.empty()) << "multi plugin DLL not found in " << src.string();
  const fs::path manifest = findPluginFile(src, "multi_plugin", /*manifest=*/true);
  ASSERT_FALSE(manifest.empty()) << "multi plugin manifest not found in " << src.string();
  fs::copy(dll, tmp / dll.filename(), fs::copy_options::overwrite_existing, ec);
  ASSERT_FALSE(ec) << "copy dll failed: " << dll.string();
  fs::copy(manifest, tmp / manifest.filename(), fs::copy_options::overwrite_existing, ec);
  ASSERT_FALSE(ec) << "copy manifest failed: " << manifest.string();

  const std::string order_file = (tmp / "order.txt").string();
  EXPECT_EQ(runAppInDir(tmp, order_file), 0);

  const auto lines = readNonEmptyLines(order_file);
  ASSERT_EQ(lines.size(), 6u) << "expected 6 lifecycle markers: " << [&] {
    std::string s;
    for (auto& l : lines) s += l + " ";
    return s;
  }();

  const size_t aInit = indexOf(lines, "multi_a:init");
  const size_t bInit = indexOf(lines, "multi_b:init");
  const size_t aShut = indexOf(lines, "multi_a:shutdown");
  const size_t bShut = indexOf(lines, "multi_b:shutdown");
  const size_t aDestroy = indexOf(lines, "multi_a:destroy");
  const size_t bDestroy = indexOf(lines, "multi_b:destroy");
  EXPECT_NE(aInit, std::string::npos); EXPECT_NE(bInit, std::string::npos);
  EXPECT_NE(aShut, std::string::npos); EXPECT_NE(bShut, std::string::npos);
  EXPECT_NE(aDestroy, std::string::npos); EXPECT_NE(bDestroy, std::string::npos);
  // 初始化：被依赖方 multi_a 先于 multi_b
  EXPECT_LT(aInit, bInit);
  // shutdown / destroy 逆序
  EXPECT_LT(bShut, aShut);
  EXPECT_LT(bDestroy, aDestroy);
  // destroy 发生在 shutdown 之后
  EXPECT_LT(aShut, aDestroy);
  EXPECT_LT(bShut, bDestroy);

  fs::remove_all(tmp, ec);
}

TEST(PluginMulti, EntryLevelApiMismatchSkipsOnlyThatEntry) {
  fs::path tmp = fs::temp_directory_path() / "appfw_multi_reject_test";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  ASSERT_FALSE(ec) << "clean temp dir failed: " << ec.message();
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << "create temp dir failed: " << ec.message();

  const fs::path src = APPFW_FAKE_PLUGIN_DIR;
  const fs::path dll = findPluginFile(src, "multi_plugin", /*manifest=*/false);
  ASSERT_FALSE(dll.empty()) << "multi plugin DLL not found in " << src.string();
  fs::copy(dll, tmp / dll.filename(), fs::copy_options::overwrite_existing, ec);
  ASSERT_FALSE(ec) << "copy dll failed: " << dll.string();

  // 覆盖清单：multi_b 的 api_version 设为 999（不匹配宿主 2），multi_a 保持 2。
  std::ofstream(tmp / "multi_plugin.json")
      << "{\n"
         "  \"schema_version\": 1,\n"
         "  \"plugins\": [\n"
         "    {\"name\":\"multi_a\",\"version\":\"1.0.0\",\"api_version\":2,"
         "\"dependencies\":[],\"provides\":[],\"requires\":[]},\n"
         "    {\"name\":\"multi_b\",\"version\":\"1.0.0\",\"api_version\":999,"
         "\"dependencies\":[\"multi_a\"],\"provides\":[],\"requires\":[]}\n"
         "  ]\n"
         "}\n";

  const std::string order_file = (tmp / "order.txt").string();
  EXPECT_EQ(runAppInDir(tmp, order_file), 0);

  const auto lines = readNonEmptyLines(order_file);
  // multi_b 被条目级拒绝：不应出现任何 multi_b 标记；multi_a 正常走完整生命周期（3 条）。
  EXPECT_FALSE(containsLine(lines, "multi_b:")) << "multi_b should be skipped";
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_NE(indexOf(lines, "multi_a:init"), std::string::npos);
  EXPECT_NE(indexOf(lines, "multi_a:shutdown"), std::string::npos);
  EXPECT_NE(indexOf(lines, "multi_a:destroy"), std::string::npos);

  fs::remove_all(tmp, ec);
}
