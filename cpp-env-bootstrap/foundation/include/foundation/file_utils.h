#pragma once

#include <foundation/foundation_api.h>
#include <cstdint>
#include <string>
#include <string_view>

namespace appfw {

// 原子写：先写同目录临时文件再 rename，失败不破坏已存在的目标文件。
// 自动创建父目录。用于案件/配置等关键数据的落盘。
APPFW_API bool atomicWrite(const std::string& path, std::string_view content);

// 文件大小（字节）；文件不存在或出错返回 0。
APPFW_API std::uintmax_t fileSize(const std::string& path);

// 递归创建目录；已存在也返回 true，失败返回 false。
APPFW_API bool ensureDirectory(const std::string& path);

} // namespace appfw
