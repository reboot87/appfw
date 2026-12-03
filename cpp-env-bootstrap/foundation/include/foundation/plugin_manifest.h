#pragma once
#include <foundation/foundation_api.h>
#include <foundation/result.h>
#include <optional>
#include <string>
#include <vector>

namespace appfw {

// 插件外部清单（与 DLL 同目录、同词干的 <name>_plugin.json）。
// 宿主可在 LoadLibrary 之前读取，用于：版本协商、list-plugins 展示（不加载 DLL）、
// 依赖/能力校验。代码内 registerFactory 仍携带依赖用于实际排序，清单与之交叉核对。
struct PluginManifest {
  std::string name;
  std::string version;
  std::optional<int> api_version;       // nullopt = 未声明（视为兼容）
  std::string description;
  std::vector<std::string> dependencies;
  std::vector<std::string> provides;
  std::vector<std::string> requires_;   // JSON 键为 "requires"；字段名避开 C++20 关键字
};

// 从 JSON 文本解析清单。必填字段缺失或 JSON 非法返回 Error。
APPFW_API Result<PluginManifest> parsePluginManifest(const std::string& text);

// 读取文件并解析。文件不存在返回 Error（调用方据此判定"无清单"并回退到代码声明）。
APPFW_API Result<PluginManifest> loadPluginManifest(const std::string& path);

} // namespace appfw
