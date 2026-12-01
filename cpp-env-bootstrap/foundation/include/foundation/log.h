#pragma once
#include <foundation/foundation_api.h>
#include <string_view>

namespace foundation::log {

enum class Level { Debug, Info, Warn, Error, Fatal };

// 简单直接的函数 API —— 编译期依赖，不是运行时服务
FOUNDATION_API void debug(std::string_view msg);
FOUNDATION_API void info(std::string_view msg);
FOUNDATION_API void warn(std::string_view msg);
FOUNDATION_API void error(std::string_view msg);
FOUNDATION_API void fatal(std::string_view msg);

FOUNDATION_API void setLevel(Level level);
FOUNDATION_API Level level();

// 设置上下文（如当前插件名），日志会自动带上，供崩溃/日志定位
FOUNDATION_API void setContext(std::string_view context);
FOUNDATION_API void clearContext();

} // namespace foundation::log

#define LOG_DEBUG(msg) foundation::log::debug(msg)
#define LOG_INFO(msg)  foundation::log::info(msg)
#define LOG_WARN(msg)  foundation::log::warn(msg)
#define LOG_ERROR(msg) foundation::log::error(msg)
#define LOG_FATAL(msg) foundation::log::fatal(msg)
