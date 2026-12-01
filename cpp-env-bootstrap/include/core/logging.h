#pragma once
#include <core/core_api.h>
#include <string>
#include <string_view>

namespace core {

enum class LogLevel { Debug, Info, Warn, Error, Fatal };

// 日志输出槽：core 只认这个极简接口，不依赖任何日志库
struct ILogSink {
  virtual ~ILogSink() = default;
  virtual void write(LogLevel level, std::string_view message) = 0;
};

// core 内部日志门面 —— 不经过服务注册表，永远可用
class CORE_API CoreLog {
public:
  static void write(LogLevel level, std::string_view message);
  static void setSink(ILogSink* sink);   // 日志插件接管时调用
  static void clearSink();               // 插件卸载时回退到内置 sink
};

#define CORE_LOG_INFO(msg)  core::CoreLog::write(core::LogLevel::Info, msg)
#define CORE_LOG_ERROR(msg) core::CoreLog::write(core::LogLevel::Error, msg)

} // namespace core
