#include <foundation/config.h>
#include <unordered_map>
#include <mutex>
#include <fstream>

namespace foundation {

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
  auto value = getString(key, std::to_string(def));
  try { return std::stoi(value); } catch (...) { return def; }
}

bool MapConfig::getBool(std::string_view key, bool def) {
  auto value = getString(key, def ? "true" : "false");
  return value == "true" || value == "1" || value == "yes";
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
    set(line.substr(0, pos), line.substr(pos + 1));
  }
  return true;
}

void MapConfig::clear() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->values.clear();
}

} // namespace foundation
