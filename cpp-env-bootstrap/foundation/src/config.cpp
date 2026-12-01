#include <foundation/config.h>
#include <unordered_map>
#include <mutex>
#include <fstream>
#include <sstream>

namespace foundation::config {
namespace {

std::mutex g_mutex;
std::unordered_map<std::string, std::string> g_values;

} // namespace

std::string getString(std::string_view key, std::string_view default_value) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_values.find(std::string(key));
  return it == g_values.end() ? std::string(default_value) : it->second;
}

int getInt(std::string_view key, int default_value) {
  auto value = getString(key, std::to_string(default_value));
  try { return std::stoi(value); } catch (...) { return default_value; }
}

bool getBool(std::string_view key, bool default_value) {
  auto value = getString(key, default_value ? "true" : "false");
  return value == "true" || value == "1" || value == "yes";
}

void set(std::string_view key, std::string_view value) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_values[std::string(key)] = std::string(value);
}

bool loadFromFile(std::string_view path) {
  std::ifstream file(std::string(path));
  if (!file.is_open()) return false;
  std::lock_guard<std::mutex> lock(g_mutex);
  std::string line;
  while (std::getline(file, line)) {
    auto pos = line.find('=');
    if (pos == std::string::npos) continue;
    std::string key = line.substr(0, pos);
    std::string value = line.substr(pos + 1);
    g_values[key] = value;
  }
  return true;
}

void clear() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_values.clear();
}

} // namespace foundation::config
