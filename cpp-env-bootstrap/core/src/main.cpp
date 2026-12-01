#include <core/core_api.h>
#include <iostream>
#include <string>
#include <exception>

// 崩溃处理器接口：当前为占位实现，后续接入 crashpad/breakpad 时替换
namespace core {
class CrashHandler {
public:
  struct Config {
    std::string dumpDirectory;
    std::string appVersion;
    std::string commitHash;
  };
  static CrashHandler& instance() {
    static CrashHandler handler;
    return handler;
  }
  void initialize(const Config& config) { config_ = config; }
  const Config& config() const { return config_; }
private:
  Config config_;
};
}

int runApplication();

int main(int argc, char** argv) {
  (void)argc; (void)argv;

  // 崩溃处理器必须在最前面初始化（含插件加载阶段）
  core::CrashHandler::instance().initialize({
    "crashes",
    core::appVersion(),
    core::gitCommitHash()
  });

  try {
    return runApplication();
  } catch (const std::exception& e) {
    std::cerr << "Fatal error: " << e.what() << "\n";
    return 1;
  }
}
