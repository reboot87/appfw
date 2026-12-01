#include <core/plugin.h>
#include <mutex>
#include <algorithm>
#include <unordered_map>

namespace core {

struct PluginRegistry::Impl {
  std::unordered_map<std::string, PluginFactory> factories;
  std::unordered_map<std::string, std::string> versions;
  std::string current_plugin;
  mutable std::mutex mutex;
};

PluginRegistry::PluginRegistry() : impl_(std::make_unique<Impl>()) {}

PluginRegistry& PluginRegistry::instance() {
  static PluginRegistry registry;
  return registry;
}

void PluginRegistry::registerFactory(const std::string& name,
                                     const std::string& version,
                                     PluginFactory factory) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->factories[name] = std::move(factory);
  impl_->versions[name] = version;
}

std::unique_ptr<IPlugin> PluginRegistry::create(const std::string& name) const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  auto it = impl_->factories.find(name);
  if (it == impl_->factories.end()) return nullptr;
  return it->second();
}

std::vector<std::string> PluginRegistry::names() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  std::vector<std::string> result;
  result.reserve(impl_->factories.size());
  for (const auto& [name, factory] : impl_->factories) {
    result.push_back(name);
  }
  std::sort(result.begin(), result.end());
  return result;
}

void PluginRegistry::setCurrentPlugin(const std::string& name) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->current_plugin = name;
}

std::string PluginRegistry::currentPlugin() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->current_plugin;
}

} // namespace core
