#pragma once
#include <core/core_api.h>
#include <string_view>

namespace core {

// 给业务插件用的完整日志接口（服务注册表里的 "core.logger"）
class CORE_API ILogger {
public:
  virtual ~ILogger() = default;
  virtual void debug(std::string_view msg) = 0;
  virtual void info(std::string_view msg) = 0;
  virtual void warn(std::string_view msg) = 0;
  virtual void error(std::string_view msg) = 0;
};

} // namespace core
