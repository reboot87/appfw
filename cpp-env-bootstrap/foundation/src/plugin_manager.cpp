#include <foundation/plugin.h>
#include <mutex>
#include <algorithm>
#include <unordered_map>

namespace appfw {

struct PluginRegistry::Impl {
  std::unordered_map<std::string, PluginFactory> factories;
  std::unordered_map<std::string, std::string> versions;
  std::string current_plugin;
  std::vector<std::string> last_modified;  // 最近一次 registerFactory 调用修改（新增/覆盖）的名字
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
  // 不管是新增还是覆盖，都记录下来。loadOne 用这个替代 set_difference
  // （set_difference 只能找新增的 key，覆盖场景会漏记录 → FreeLibrary 后 SIGSEGV）
  impl_->last_modified.push_back(name);
}

std::unique_ptr<IPlugin> PluginRegistry::create(const std::string& name) const {
  PluginFactory factory;
  // 必须先在锁内拷贝 factory，出锁后再调。如果持锁调：
  //   factory 内部若重入 PluginRegistry::registerFactory / create
  //   → 递归加锁 impl_->mutex → deadlock。
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto it = impl_->factories.find(name);
    if (it == impl_->factories.end()) return nullptr;
    factory = it->second;
  }
  return factory();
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

void PluginRegistry::removeFactories(const std::vector<std::string>& names) {
  // 把要销毁的 std::function 先 move 到 graveyard，出锁后再析构。
  // 若持锁析构，捕获对象的析构函数一旦重入注册表（注册/查询）就会死锁。
  std::vector<PluginFactory> graveyard;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (const auto& n : names) {
      auto it = impl_->factories.find(n);
      if (it != impl_->factories.end()) {
        graveyard.push_back(std::move(it->second));
        impl_->factories.erase(it);
      }
      impl_->versions.erase(n);
    }
  }
  // graveyard 在此析构（不持锁）
}

void PluginRegistry::clearAllFactories() {
  std::vector<PluginFactory> graveyard;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    graveyard.reserve(impl_->factories.size());
    for (auto& kv : impl_->factories) graveyard.push_back(std::move(kv.second));
    impl_->factories.clear();
    impl_->versions.clear();
    impl_->last_modified.clear();   // 防止清空后 consumeModified 返回陈旧名字
  }
  // graveyard 在此析构（不持锁）
}

void PluginRegistry::clearModified() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->last_modified.clear();
}

std::vector<std::string> PluginRegistry::consumeModified() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  // 去重：同一 DLL 的 entry 可能多次注册同一个 key
  std::sort(impl_->last_modified.begin(), impl_->last_modified.end());
  impl_->last_modified.erase(
    std::unique(impl_->last_modified.begin(), impl_->last_modified.end()),
    impl_->last_modified.end());
  auto result = std::move(impl_->last_modified);
  impl_->last_modified.clear();
  return result;
}

PluginRegistry::~PluginRegistry() = default;

} // namespace appfw
