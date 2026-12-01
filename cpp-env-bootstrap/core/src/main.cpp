#include <core/application.h>
#include <core/core_api.h>
#include <foundation/log.h>
#include <foundation/log_scope.h>
#include <foundation/config.h>
#include <iostream>
#include <string>
#include <exception>
#include <memory>

// 崩溃处理器占位（后续接入 crashpad/breakpad）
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

namespace {

// Composition Root：全程序唯一决定"用哪个实现"的地方
// 不同场景换实现，只改这个函数（编译宏 / 配置开关 / 命令行参数）
std::unique_ptr<foundation::ILogger> makeLogger(foundation::IConfig& config) {
  auto backend = config.getString("log.backend", "stdout");
  if (backend == "null") {
    return std::make_unique<foundation::NullLogger>();
  }
  // 默认标准输出。实际项目里这里可加 FileLogger / SyslogLogger / QtLogger 等
  return std::make_unique<foundation::StdoutLogger>();
}

} // namespace

int main(int argc, char** argv) {
  (void)argc; (void)argv;

  // 崩溃处理器最早初始化（含插件加载阶段）
  core::CrashHandler::instance().initialize({
    "crashes", core::appVersion(), core::gitCommitHash()
  });

  // 入口处组装依赖：先配置，再由配置决定日志实现
  foundation::MapConfig config;
  config.loadFromFile("app.conf");
  auto logger = makeLogger(config);

  // 根作用域：Composition Root 仍然显式注入 logger，
  // 但深层代码可以用 logInfo()/logError() 而不必层层传参。
  foundation::ScopedLogger logScope(*logger);

  try {
    return core::runApplication(*logger, config);   // 显式注入
  } catch (const std::exception& e) {
    foundation::logFatal(std::string("fatal error: ") + e.what());
    return 1;
  }
}
