#include <core/plugin.h>
#include <core/logging.h>
#include <core/logger.h>
#include <iostream>
#include <memory>

// 一个实现同时满足两个角色：
//   core::ILogSink —— 接管 core 内部日志
//   core::ILogger  —— 给业务插件用的日志服务
class LoggingPlugin final : public core::IPlugin,
                            public core::ILogger,
                            public core::ILogSink {
public:
  const core::PluginInfo& info() const override { return info_; }

  bool initialize(core::ServiceRegistry& registry) override {
    // 1) 先接管 core 的日志通道，启动期日志在此刻 flush 过来
    core::CoreLog::setSink(this);

    // 2) 再把完整日志服务注册给业务插件
    //    用 shared_ptr<void> 持有，避免 unique_ptr 转移后 this 失效
    registry.registerService<core::ILogger>(
      "core.logger", std::shared_ptr<core::ILogger>(this, [](core::ILogger*) {}));
    return true;
  }

  void shutdown() override {
    core::CoreLog::clearSink();   // 回退到内置 sink，避免悬垂指针
  }

  // ---- core::ILogSink ----
  void write(core::LogLevel level, std::string_view msg) override {
    const char* tag = "INFO";
    if (level == core::LogLevel::Warn)  tag = "WARN";
    if (level == core::LogLevel::Error) tag = "ERROR";
    if (level == core::LogLevel::Fatal) tag = "FATAL";
    std::cout << "[logging plugin] [" << tag << "] " << msg << "\n";
  }

  // ---- core::ILogger ----
  void debug(std::string_view msg) override { write(core::LogLevel::Debug, msg); }
  void info(std::string_view msg) override  { write(core::LogLevel::Info, msg); }
  void warn(std::string_view msg) override  { write(core::LogLevel::Warn, msg); }
  void error(std::string_view msg) override { write(core::LogLevel::Error, msg); }

private:
  core::PluginInfo info_{"logging", "1.0.0", {}};
};

CORE_REGISTER_PLUGIN(LoggingPlugin, "logging", "1.0.0")
