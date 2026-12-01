#pragma once
#include <foundation/foundation_api.h>
#include <foundation/log.h>
#include <string_view>

namespace foundation {

// 作用域 logger：把已注入的 logger 放进当前作用域，
// 让深层代码用 logInfo() 写日志，而不必每一层函数都传 ILogger&。
//
// 注意：这不是回到全局可变日志。
// - 实例由 Composition Root 显式创建并传入（DI 仍然存在）
// - 作用域用 RAII 管理，离开作用域自动恢复
// - 未设置作用域时回退到 NullLogger，不会崩
class FOUNDATION_API ScopedLogger final {
public:
  explicit ScopedLogger(ILogger& logger);
  ~ScopedLogger();

  ScopedLogger(const ScopedLogger&) = delete;
  ScopedLogger& operator=(const ScopedLogger&) = delete;

  static ILogger& current();

private:
  ILogger* previous_;
};

// 便捷函数：深层代码调用它们，不再需要 logger 参数。
inline void logDebug(std::string_view msg) { ScopedLogger::current().debug(msg); }
inline void logInfo(std::string_view msg)  { ScopedLogger::current().info(msg); }
inline void logWarn(std::string_view msg)  { ScopedLogger::current().warn(msg); }
inline void logError(std::string_view msg) { ScopedLogger::current().error(msg); }
inline void logFatal(std::string_view msg) { ScopedLogger::current().fatal(msg); }

} // namespace foundation
