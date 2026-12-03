#include <foundation/plugin_manifest.h>
#include <foundation/json.h>
#include <fstream>
#include <sstream>

namespace appfw {

#ifdef APPFW_HAS_NLOHMANN
namespace {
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
} // namespace
#endif

Result<PluginManifest> parsePluginManifest(const std::string& text) {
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

  PluginManifest m;
  if (!j.contains("name") || !j["name"].is_string())
    return Error{"manifest missing required string field 'name'"};
  m.name = j["name"].get<std::string>();
  if (m.name.empty()) return Error{"manifest 'name' must not be empty"};

  if (!j.contains("version") || !j["version"].is_string())
    return Error{"manifest missing required string field 'version'"};
  m.version = j["version"].get<std::string>();

  if (j.contains("api_version") && j["api_version"].is_number_integer())
    m.api_version = j["api_version"].get<int>();

  if (j.contains("description") && j["description"].is_string())
    m.description = j["description"].get<std::string>();

  m.dependencies = toStringArray(j, "dependencies");
  m.provides = toStringArray(j, "provides");
  m.requires_ = toStringArray(j, "requires");
  return m;
#else
  (void)text;
  return Error{"manifest parsing requires nlohmann json (APPFW_USE_NLOHMANN=OFF)"};
#endif
}

Result<PluginManifest> loadPluginManifest(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return Error{"manifest file not found: " + path};
  std::ostringstream ss;
  ss << in.rdbuf();
  return parsePluginManifest(ss.str());
}

} // namespace appfw
