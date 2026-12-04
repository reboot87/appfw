#include <foundation/plugin_manifest.h>
#include <foundation/json.h>
#include <fstream>
#include <sstream>

namespace appfw {

namespace {

// schema_version 相关错误统一用此前缀开头，isManifestSchemaVersionError 据此判定。
const char* const kSchemaErrorPrefix = "manifest schema_version";

constexpr int kMaxSupportedSchemaVersion = 1;

#ifdef APPFW_HAS_NLOHMANN
// 容错取字符串数组：字段缺失 / 非数组 / 元素非字符串 → 返回空（不报错）。
std::vector<std::string> toStringArray(const appfw::json& j, const char* key) {
  std::vector<std::string> out;
  if (!j.contains(key)) return out;
  const auto& v = j[key];
  if (!v.is_array()) return out;
  for (const auto& e : v) {
    if (e.is_string()) out.push_back(e.get<std::string>());
  }
  return out;
}

// 从一个 JSON 对象解析单个插件条目（不含 schema_version 校验）。
Result<PluginManifest> parseManifestEntry(const appfw::json& obj) {
  if (!obj.is_object()) return Error{"manifest entry must be a JSON object"};

  PluginManifest m;
  if (!obj.contains("name") || !obj["name"].is_string())
    return Error{"manifest missing required string field 'name'"};
  m.name = obj["name"].get<std::string>();
  if (m.name.empty()) return Error{"manifest 'name' must not be empty"};

  if (!obj.contains("version") || !obj["version"].is_string())
    return Error{"manifest missing required string field 'version'"};
  m.version = obj["version"].get<std::string>();

  if (obj.contains("api_version") && obj["api_version"].is_number_integer())
    m.api_version = obj["api_version"].get<int>();

  if (obj.contains("description") && obj["description"].is_string())
    m.description = obj["description"].get<std::string>();

  m.dependencies = toStringArray(obj, "dependencies");
  m.provides = toStringArray(obj, "provides");
  m.requires_ = toStringArray(obj, "requires");
  return m;
}

// 解析文件级 schema_version：缺省 → 1；非整数/越界 → 错误（前缀命中）。
Result<int> parseSchemaVersion(const appfw::json& root) {
  if (!root.contains("schema_version")) return kMaxSupportedSchemaVersion;  // 缺省视为 1
  const auto& v = root["schema_version"];
  if (!v.is_number_integer())
    return Error{std::string(kSchemaErrorPrefix) + " must be an integer"};
  const int sv = v.get<int>();
  if (sv < 1)
    return Error{std::string(kSchemaErrorPrefix) + " must be >= 1"};
  if (sv > kMaxSupportedSchemaVersion)
    return Error{std::string(kSchemaErrorPrefix) + " " + std::to_string(sv) +
                 " not supported (max " + std::to_string(kMaxSupportedSchemaVersion) + ")"};
  return sv;
}
#endif  // APPFW_HAS_NLOHMANN

}  // namespace

int manifestMaxSupportedSchemaVersion() noexcept {
  return kMaxSupportedSchemaVersion;
}

bool isManifestSchemaVersionError(const Error& error) noexcept {
  return error.message.rfind(kSchemaErrorPrefix, 0) == 0;
}

Result<PluginManifestFile> parsePluginManifestFile(const std::string& text) {
#ifdef APPFW_HAS_NLOHMANN
  appfw::json j;
  try {
    j = appfw::json::parse(text);
  } catch (const std::exception& e) {
    return Error{std::string("manifest is not valid JSON: ") + e.what()};
  } catch (...) {
    return Error{"manifest is not valid JSON"};
  }
  if (!j.is_object()) return Error{"manifest root must be a JSON object"};

  auto svr = parseSchemaVersion(j);
  if (!svr.ok()) return svr.error();

  PluginManifestFile f;
  f.schema_version = svr.value();

  const bool hasPlugins = j.contains("plugins");
  const bool hasName = j.contains("name");
  if (hasPlugins && hasName)
    return Error{"manifest must not contain both top-level 'name' and 'plugins'"};

  if (hasPlugins) {
    const auto& arr = j["plugins"];
    if (!arr.is_array()) return Error{"manifest 'plugins' must be a JSON array"};
    if (arr.empty()) return Error{"manifest 'plugins' array must not be empty"};
    for (const auto& e : arr) {
      auto r = parseManifestEntry(e);
      if (!r.ok()) return r.error();
      f.plugins.push_back(std::move(r.value()));
    }
  } else {
    auto r = parseManifestEntry(j);
    if (!r.ok()) return r.error();
    f.plugins.push_back(std::move(r.value()));
  }
  return f;
#else
  (void)text;
  return Error{"manifest parsing requires nlohmann json (APPFW_USE_NLOHMANN=OFF)"};
#endif
}

Result<PluginManifestFile> loadPluginManifestFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return Error{"manifest file not found: " + path};
  std::ostringstream ss;
  ss << in.rdbuf();
  return parsePluginManifestFile(ss.str());
}

Result<PluginManifest> parsePluginManifest(const std::string& text) {
  auto r = parsePluginManifestFile(text);
  if (!r.ok()) return r.error();
  if (r.value().plugins.size() != 1)
    return Error{"parsePluginManifest expects exactly one plugin entry (got " +
                 std::to_string(r.value().plugins.size()) + ")"};
  return r.value().plugins.front();
}

Result<PluginManifest> loadPluginManifest(const std::string& path) {
  auto r = loadPluginManifestFile(path);
  if (!r.ok()) return r.error();
  if (r.value().plugins.size() != 1)
    return Error{"loadPluginManifest expects exactly one plugin entry (got " +
                 std::to_string(r.value().plugins.size()) + ")"};
  return r.value().plugins.front();
}

}  // namespace appfw
