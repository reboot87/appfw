#pragma once

#include <foundation/foundation_api.h>
#include <foundation/result.h>
#include <string>

// JSON 能力：nlohmann/json 封装在 appfw 命名空间后。
// 硬约束：第三方只允许出现在 foundation 内部。产品/core/插件/测试
// 只写 appfw::json，不写 nlohmann::、也不 #include <nlohmann/...>。
// 本头是唯一包含 nlohmann 的地方；关闭 APPFW_USE_NLOHMANN 时退化为桩。
#ifdef APPFW_HAS_NLOHMANN
  #include <nlohmann/json.hpp>
namespace appfw {
using json = nlohmann::json; // 薄封装（零开销）。如需彻底隔离第三方头再改 pimpl。
}
#else
namespace appfw {
struct json {}; // 桩：无 nlohmann 时占位，相关函数返回错误/false。
}
#endif

namespace appfw {

// 从文件解析 JSON。成功返回 Result<json>；文件不可读/解析失败返回 Error。
APPFW_API Result<json> jsonFromFile(const std::string& path);

// 把 JSON 以 2 空格缩进原子写入文件（先写临时文件再 rename）。成功返回 true。
APPFW_API bool jsonToFile(const std::string& path, const json& value);

} // namespace appfw
