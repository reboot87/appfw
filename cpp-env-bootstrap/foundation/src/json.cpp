#include <foundation/json.h>
#include <foundation/file_utils.h>

#include <fstream>
#include <sstream>

namespace appfw {

#ifdef APPFW_HAS_NLOHMANN

Result<json> jsonFromFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return Error{"cannot open file: " + path};
  std::ostringstream ss;
  ss << in.rdbuf();
  try {
    return json::parse(ss.str());
  } catch (const std::exception& e) {
    return Error{std::string("json parse error: ") + e.what()};
  }
}

bool jsonToFile(const std::string& path, const json& value) {
  return atomicWrite(path, value.dump(2));
}

#else // 桩：无 nlohmann，功能不可用但保证可编译。

Result<json> jsonFromFile(const std::string&) {
  return Error{"json support disabled (APPFW_USE_NLOHMANN=OFF)"};
}

bool jsonToFile(const std::string&, const json&) { return false; }

#endif

} // namespace appfw
