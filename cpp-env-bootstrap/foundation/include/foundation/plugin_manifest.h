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

// 一整个清单文件：文件级 schema_version + 一个或多个插件条目。
// 单对象清单 → plugins.size()==1；含 "plugins" 数组 → N 条。
// schema_version 缺省视为 1；显式非整数或超过支持的最大值 → 解析错误。
struct PluginManifestFile {
  int schema_version = 1;
  std::vector<PluginManifest> plugins;
};

// 支持的最大 schema_version。未知更高版本必须拒绝（避免用旧语义误读新格式）。
APPFW_API int manifestMaxSupportedSchemaVersion() noexcept;

// 解析整份清单文本（单对象或 "plugins" 数组）。
APPFW_API Result<PluginManifestFile> parsePluginManifestFile(const std::string& text);

// 读取文件并解析整份清单。
APPFW_API Result<PluginManifestFile> loadPluginManifestFile(const std::string& path);

// 单条目语义：解析单对象清单；若文件含 0 或 >1 个条目则返回错误。
// 兼容保留，内部委托 parsePluginManifestFile。
APPFW_API Result<PluginManifest> parsePluginManifest(const std::string& text);

// 读取文件并解析（单条目语义）。文件不存在返回 Error
// （调用方据此判定"无清单"并回退到代码声明）。
APPFW_API Result<PluginManifest> loadPluginManifest(const std::string& path);

// 解析错误是否由不支持/非法的 schema_version 引起。
// 调用方据此决定「整 DLL 拒绝」而非降级为无清单（见 core/application.cpp）。
APPFW_API bool isManifestSchemaVersionError(const Error& error) noexcept;

} // namespace appfw
