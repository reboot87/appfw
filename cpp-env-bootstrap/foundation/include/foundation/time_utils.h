#pragma once

#include <foundation/foundation_api.h>
#include <cstdint>
#include <string>
#include <string_view>

namespace appfw {

// 当前 Unix 时间（毫秒，UTC）。
APPFW_API std::int64_t nowMillis();

// 把 Unix 毫秒格式化为 ISO8601 UTC："YYYY-MM-DDTHH:MM:SS.mmmZ"。
APPFW_API std::string formatIso8601Utc(std::int64_t millis);

// 解析 ISO8601 UTC 时间串（"YYYY-MM-DDTHH:MM:SS[.mmm]Z"，仅接受 Z 时区）。
// 成功返回 true 并写入 millisOut；失败返回 false，millisOut 不变。
APPFW_API bool parseIso8601(std::string_view text, std::int64_t& millisOut);

} // namespace appfw
