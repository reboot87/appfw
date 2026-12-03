#include <foundation/crash_handler.h>
#include <foundation/result.h>

#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string>

// 崩溃捕获测试辅助程序：安装处理器后按模式触发真实崩溃。
// 用法：crash_probe <segv|abort|terminate> <dumpDirectory>
int main(int argc, char** argv) {
  if (argc < 3) return 2;

  appfw::CrashHandlerConfig config;
  config.dumpDirectory = argv[2];
  config.appVersion = "crash-probe-1.0";
  config.commitHash = "deadbeef";
  config.applicationName = "crash_probe";

  appfw::Error error;
  if (!appfw::installCrashHandler(config, error)) return 3;

  const std::string mode = argv[1];
  if (mode == "segv") {
    volatile int* pointer = nullptr;
    *pointer = 42;
    return 4;
  }
  if (mode == "abort") {
    std::abort();
  }
  if (mode == "terminate") {
    throw std::runtime_error("boom");
  }
  return 5;
}
