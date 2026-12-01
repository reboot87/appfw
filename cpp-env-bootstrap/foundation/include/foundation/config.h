#pragma once
#include <foundation/foundation_api.h>
#include <string>
#include <string_view>

namespace foundation::config {

// 编译期依赖的配置 API，全局唯一状态（在 foundation.dll 里）
FOUNDATION_API std::string getString(std::string_view key, std::string_view default_value = "");
FOUNDATION_API int getInt(std::string_view key, int default_value = 0);
FOUNDATION_API bool getBool(std::string_view key, bool default_value = false);

FOUNDATION_API void set(std::string_view key, std::string_view value);
FOUNDATION_API bool loadFromFile(std::string_view path);  // 可选：简单 key=value 格式
FOUNDATION_API void clear();

} // namespace foundation::config
