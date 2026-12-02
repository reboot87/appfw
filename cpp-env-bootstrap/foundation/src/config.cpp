#include <foundation/config.h>
#include <unordered_map>
#include <mutex>
#include <fstream>
#include <cctype>

namespace appfw {

namespace {
// 去掉首尾空白，包含 Windows 的 '\r'（CRLF 文件在非 Windows 平台读取时
// 不会自动转换，值末尾会残留 '\r' → 相对路径拼错 → 插件目录找不到）。
std::string trim(std::string_view s) {
  auto is_ws = [](unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
  };
  size_t b = 0, e = s.size();
  while (b < e && is_ws(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && is_ws(static_cast<unsigned char>(s[e - 1]))) --e;
  return std::string(s.substr(b, e - b));
}
} // namespace

struct MapConfig::Impl {
  std::mutex mutex;
  std::unordered_map<std::string, std::string> values;
};

MapConfig::MapConfig() : impl_(std::make_unique<Impl>()) {}
MapConfig::~MapConfig() = default;

std::string MapConfig::getString(std::string_view key, std::string_view def) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  auto it = impl_->values.find(std::string(key));
  return it == impl_->values.end() ? std::string(def) : it->second;
}

int MapConfig::getInt(std::string_view key, int def) {
  auto value = getString(key, "");
  if (value.empty()) return def;   // 缺失或空值 → 用默认值
  try {
    size_t consumed = 0;
    int parsed = std::stoi(value, &consumed);
    // std::stoi 会接受 "8080abc" 这种前缀数字。要求整串都被消费，
    // 否则视为非法配置返回默认值，避免静默得到错误端口/尺寸。
    if (consumed != value.size()) return def;
    return parsed;
  } catch (...) {
    return def;
  }
}

bool MapConfig::getBool(std::string_view key, bool def) {
  auto value = getString(key, "");
  if (value.empty()) return def;
  std::string lower;
  lower.reserve(value.size());
  for (char c : value) lower.push_back(
    static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") return true;
  if (lower == "false" || lower == "0" || lower == "no" || lower == "off") return false;
  return def;   // 无法识别的值 → 回退默认值（旧实现固定返回 false，忽略 def=true）
}

void MapConfig::set(std::string_view key, std::string_view value) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->values[std::string(key)] = std::string(value);
}

bool MapConfig::loadFromFile(std::string_view path) {
  std::ifstream file{std::string(path)};
  if (!file.is_open()) return false;
  std::string line;
  while (std::getline(file, line)) {
    auto pos = line.find('=');
    if (pos == std::string::npos) continue;
    // 支持 # / ; 注释；并去掉 key/value 两侧空白与尾部 '\r'
    auto key = trim(std::string_view(line).substr(0, pos));
    if (key.empty() || key[0] == '#' || key[0] == ';') continue;
    auto value = trim(std::string_view(line).substr(pos + 1));
    set(key, value);
  }
  return true;
}

void MapConfig::clear() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->values.clear();
}

} // namespace appfw
