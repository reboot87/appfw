#pragma once

#include <foundation/foundation_api.h>
#include <string>

namespace appfw {

// 生成 UUID v4（随机）字符串，小写带连字符，形如
// "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx"。线程安全（thread_local 引擎）。
APPFW_API std::string newUuid();

} // namespace appfw
