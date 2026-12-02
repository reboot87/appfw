#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace appfw {

// 跨平台路径工具：std::filesystem 的薄封装，统一返回 UTF-8 友好的 std::string。
// 命名加 path 前缀，避免与 string_utils 的 join 等混淆。

inline std::string pathJoin(std::string_view a, std::string_view b) {
  return (std::filesystem::path(a) / std::filesystem::path(b)).string();
}

inline std::string pathNormalize(std::string_view p) {
  return std::filesystem::path(p).lexically_normal().string();
}

inline std::string pathExtension(std::string_view p) {
  return std::filesystem::path(p).extension().string();
}

inline std::string pathFilename(std::string_view p) {
  return std::filesystem::path(p).filename().string();
}

inline std::string pathParent(std::string_view p) {
  return std::filesystem::path(p).parent_path().string();
}

} // namespace appfw
