#include <foundation/cancellation_token.h>
#include <foundation/id.h>
#include <foundation/process.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef PROCESS_PROBE_PATH
#error "PROCESS_PROBE_PATH must be defined by the build system"
#endif

namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

const std::string kProbe = PROCESS_PROBE_PATH;

appfw::ProcessOptions probeOptions(std::vector<std::string> arguments) {
  appfw::ProcessOptions options;
  options.executable = kProbe;
  options.arguments = std::move(arguments);
  return options;
}

std::string trimLineEndings(std::string text) {
  while (!text.empty() &&
         (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
    text.pop_back();
  }
  return text;
}

class TempDirectory {
 public:
  TempDirectory()
      : path_(fs::temp_directory_path() / ("appfw_process_" + appfw::newUuid())) {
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

}  // namespace

TEST(Process, ExitCodeIsPropagated) {
  const auto result = appfw::runProcess(probeOptions({"--exit", "7"}), 10000);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().exitCode, 7);
}

TEST(Process, CapturesStandardOutput) {
  const auto result =
      appfw::runProcess(probeOptions({"--stdout", "hello world"}), 10000);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().exitCode, 0);
  EXPECT_EQ(result.value().standardOutput, "hello world");
  EXPECT_TRUE(result.value().standardError.empty());
}

TEST(Process, CapturesStandardError) {
  const auto result =
      appfw::runProcess(probeOptions({"--stderr", "oops"}), 10000);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().exitCode, 0);
  EXPECT_EQ(result.value().standardError, "oops");
  EXPECT_TRUE(result.value().standardOutput.empty());
}

TEST(Process, RoundTripsStdin) {
  const std::string input = "line one\nline two\n";
  const auto result =
      appfw::runProcess(probeOptions({"--stdin-echo"}), 10000, input);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().exitCode, 0);
  EXPECT_EQ(result.value().standardOutput, input);
}

TEST(Process, AppliesWorkingDirectory) {
  TempDirectory directory;
  auto options = probeOptions({"--pwd"});
  options.workingDirectory = directory.path().string();

  const auto result = appfw::runProcess(options, 10000);
  ASSERT_TRUE(result.ok()) << result.error().message;

  std::error_code ec;
  const fs::path expected = fs::weakly_canonical(directory.path(), ec);
  const fs::path actual = fs::weakly_canonical(
      fs::path(trimLineEndings(result.value().standardOutput)), ec);
  EXPECT_EQ(actual.string(), expected.string());
}

TEST(Process, AppliesExtraEnvironmentVariables) {
  auto options = probeOptions({"--env", "APPFW_PROBE_TEST_VAR"});
  options.environment = {{"APPFW_PROBE_TEST_VAR", "extra-value"}};

  const auto result = appfw::runProcess(options, 10000);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(trimLineEndings(result.value().standardOutput), "extra-value");
}

TEST(Process, TimesOutAndKillsChild) {
  const auto startedAt = std::chrono::steady_clock::now();
  const auto result =
      appfw::runProcess(probeOptions({"--sleep", "5000"}), 100);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - startedAt);

  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("timeout"), std::string::npos)
      << result.error().message;
  EXPECT_LT(elapsed, 3000ms);
}

TEST(Process, CancellationKillsChild) {
  appfw::CancellationTokenSource source;
  std::thread canceller([&source] {
    std::this_thread::sleep_for(150ms);
    source.cancel();
  });

  const auto startedAt = std::chrono::steady_clock::now();
  const auto result = appfw::runProcess(probeOptions({"--sleep", "5000"}), 0,
                                        {}, source.token());
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - startedAt);
  canceller.join();

  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("canceled"), std::string::npos)
      << result.error().message;
  EXPECT_LT(elapsed, 3000ms);
}

TEST(Process, StreamsOutputThroughCallback) {
  std::mutex mutex;
  std::string stdoutText;
  std::string stderrText;

  auto options =
      probeOptions({"--stdout", "stream out", "--stderr", "stream err"});
  options.onOutput = [&](bool isStderr, const char* data, std::size_t size) {
    std::lock_guard<std::mutex> lock(mutex);
    (isStderr ? stderrText : stdoutText).append(data, size);
  };

  const auto result = appfw::runProcess(options, 10000);
  ASSERT_TRUE(result.ok()) << result.error().message;

  std::lock_guard<std::mutex> lock(mutex);
  EXPECT_EQ(stdoutText, "stream out");
  EXPECT_EQ(stderrText, "stream err");
  EXPECT_TRUE(result.value().standardOutput.empty());
  EXPECT_TRUE(result.value().standardError.empty());
}

TEST(Process, FailsWhenOutputExceedsLimit) {
  auto options = probeOptions({"--big", "100000"});
  options.maxBufferedOutputBytes = 1024;

  const auto result = appfw::runProcess(options, 10000);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("output exceeds"), std::string::npos)
      << result.error().message;
}

TEST(Process, FailsWhenExecutableMissing) {
  auto options = probeOptions({});
  options.executable =
      (fs::temp_directory_path() / "appfw_no_such_probe.exe").string();

  const auto result = appfw::runProcess(options, 10000);
  ASSERT_FALSE(result.ok());
  EXPECT_FALSE(result.error().message.empty());
}
