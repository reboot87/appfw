#include <core/application.h>
#include <core/core_api.h>
#include <core/stop_token.h>
#include <foundation/crash_handler.h>
#include <foundation/log.h>
#include <foundation/log_scope.h>
#include <foundation/config.h>
#include <iostream>
#include <string>
#include <exception>
#include <memory>

namespace {

// Composition Root：全程序唯一决定"用哪个实现"的地方
// 不同场景换实现，只改这个函数（编译宏 / 配置开关 / 命令行参数）
std::unique_ptr<appfw::ILogger> makeLogger(appfw::IConfig& config) {
  auto backend = config.getString("log.backend", "stdout");
  if (backend == "null") {
    return std::make_unique<appfw::NullLogger>();
  }
  // 默认标准输出。实际项目里这里可加 FileLogger / SyslogLogger / QtLogger 等
  return std::make_unique<appfw::StdoutLogger>();
}

} // namespace

int main(int argc, char** argv) {
  // 崩溃处理器最早初始化（含插件加载阶段）
  appfw::CrashHandlerConfig crashConfig;
  crashConfig.dumpDirectory = "crashes";
  crashConfig.appVersion = appfw::appVersion();
  crashConfig.commitHash = appfw::gitCommitHash();
  crashConfig.applicationName = "CppBootstrap";
  appfw::Error crashError;
  if (!appfw::installCrashHandler(crashConfig, crashError)) {
    std::cerr << "warning: crash handler disabled: " << crashError.message
              << "\n";
  }

  // 安装优雅停止信号处理（Ctrl-C / SIGTERM → requestStop）；幂等，失败不致命。
  appfw::installStopSignalHandler();

  // 入口处组装依赖：先配置，再由配置决定日志实现
  appfw::MapConfig config;
  config.loadFromFile("app.conf");
  auto logger = makeLogger(config);

  // 根作用域：Composition Root 仍然显式注入 logger，
  // 但深层代码可以用 logInfo()/logError() 而不必层层传参。
  appfw::ScopedLogger logScope(*logger);

  try {
    return appfw::runApplication(argc, argv, *logger, config);   // 显式注入
  } catch (const std::exception& e) {
    appfw::logFatal(std::string("fatal error: ") + e.what());
    return 1;
  }
}
