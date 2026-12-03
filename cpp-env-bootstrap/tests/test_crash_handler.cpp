#include <foundation/crash_handler.h>
#include <foundation/id.h>
#include <foundation/process.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef CRASH_PROBE_PATH
#error "CRASH_PROBE_PATH must be defined by the build system"
#endif

namespace {

namespace fs = std::filesystem;

const std::string kProbe = CRASH_PROBE_PATH;

class TempDirectory {
 public:
  TempDirectory()
      : path_(fs::temp_directory_path() /
              ("appfw_crash_" + appfw::newUuid())) {
    std::error_code ec;
    fs::create_directories(path_, ec);
  }
  ~TempDirectory() {
    std::error_code ec;
    fs::remove_all(path_, ec);
  }

  const fs::path& path() const { return path_; }

 private:
  fs::path path_;
};

std::vector<fs::path> filesIn(const fs::path& directory) {
  std::vector<fs::path> files;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(directory, ec)) {
    if (entry.is_regular_file(ec)) files.push_back(entry.path());
  }
  return files;
}

fs::path findFirstWithExtension(const std::vector<fs::path>& files,
                                const std::string& extension) {
  for (const auto& file : files) {
    if (file.extension().string() == extension) return file;
  }
  return {};
}

std::string readFile(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::ostringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

appfw::ProcessResult runCrashProbe(const std::string& mode,
                                   const fs::path& directory) {
  appfw::ProcessOptions options;
  options.executable = kProbe;
  options.arguments = {mode, directory.u8string()};
  auto result = appfw::runProcess(options, 30000);
  if (!result) throw std::runtime_error(result.error().message);
  return result.value();
}

}  // namespace

TEST(CrashHandler, InstallAndUninstallLifecycle) {
  TempDirectory directory;
  appfw::CrashHandlerConfig config;
  config.dumpDirectory = directory.path().u8string();
  config.appVersion = "1.2.3";

  appfw::Error error;
  ASSERT_TRUE(appfw::installCrashHandler(config, error)) << error.message;
  EXPECT_TRUE(appfw::crashHandlerInstalled());
  EXPECT_TRUE(fs::exists(directory.path()));

  // 重复安装应替换旧配置而不是失败。
  ASSERT_TRUE(appfw::installCrashHandler(config, error)) << error.message;
  EXPECT_TRUE(appfw::crashHandlerInstalled());

  appfw::uninstallCrashHandler();
  EXPECT_FALSE(appfw::crashHandlerInstalled());
  appfw::uninstallCrashHandler();  // 幂等
}

TEST(CrashHandler, SegfaultWritesDumpAndMetadata) {
  TempDirectory directory;
  const auto result = runCrashProbe("segv", directory.path());
  EXPECT_NE(result.exitCode, 0);

  const auto files = filesIn(directory.path());
#ifdef _WIN32
  const auto dump = findFirstWithExtension(files, ".dmp");
  ASSERT_FALSE(dump.empty()) << "no minidump generated";
  EXPECT_GT(fs::file_size(dump), 0u);
#else
  const auto dump = findFirstWithExtension(files, ".txt");
  ASSERT_FALSE(dump.empty()) << "no crash report generated";
#endif

  const auto metadata = findFirstWithExtension(files, ".txt");
  ASSERT_FALSE(metadata.empty()) << "no metadata generated";
  const std::string text = readFile(metadata);
  EXPECT_NE(text.find("app=crash_probe"), std::string::npos) << text;
  EXPECT_NE(text.find("version=crash-probe-1.0"), std::string::npos) << text;
  EXPECT_NE(text.find("commit=deadbeef"), std::string::npos) << text;
}

TEST(CrashHandler, AbortWritesReport) {
#ifdef _WIN32
  // MinGW 的 std::abort 直接终止进程，不经过未处理异常过滤器；
  // Windows 侧契约只覆盖 SEH 未处理异常与 std::terminate。
  GTEST_SKIP() << "std::abort bypasses the Windows unhandled exception filter";
#else
  TempDirectory directory;
  const auto result = runCrashProbe("abort", directory.path());
  EXPECT_NE(result.exitCode, 0);
  EXPECT_FALSE(filesIn(directory.path()).empty());
#endif
}

TEST(CrashHandler, TerminateWritesReport) {
  TempDirectory directory;
  const auto result = runCrashProbe("terminate", directory.path());
  EXPECT_NE(result.exitCode, 0);

  const auto files = filesIn(directory.path());
  ASSERT_FALSE(files.empty()) << "no report generated for std::terminate";
  const auto metadata = findFirstWithExtension(files, ".txt");
  ASSERT_FALSE(metadata.empty());
  const std::string text = readFile(metadata);
  EXPECT_NE(text.find("reason=std::terminate"), std::string::npos) << text;
}
