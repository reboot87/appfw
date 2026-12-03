#include <foundation/plugin.h>
#include <mutex>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <vector>

namespace appfw {

struct PluginRegistry::Impl {
  std::unordered_map<std::string, PluginFactory> factories;
  std::unordered_map<std::string, std::string> versions;
  std::unordered_map<std::string, std::vector<std::string>> deps;  // name → 依赖列表（注册时携带）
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
                                     std::vector<std::string> dependencies,
                                     PluginFactory factory) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->factories[name] = std::move(factory);
  impl_->versions[name] = version;
  // 依赖在注册时即已知（早于 create/initialize），可用于拓扑排序。
  // 覆盖注册时也覆盖依赖，保持与 factory 一致。
  impl_->deps[name] = std::move(dependencies);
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
      impl_->deps.erase(n);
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
    impl_->deps.clear();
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

TopologyOrder PluginRegistry::topologicalOrder() const {
  // 锁内拷贝图，锁外计算（纯计算不重入注册表，持锁亦可，但与 create() 保持出锁模式）
  std::unordered_map<std::string, std::vector<std::string>> deps;
  std::vector<std::string> nodes;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    deps = impl_->deps;
    nodes.reserve(impl_->factories.size());
    for (const auto& kv : impl_->factories) nodes.push_back(kv.first);
  }
  std::sort(nodes.begin(), nodes.end());

  std::unordered_set<std::string> node_set(nodes.begin(), nodes.end());

  // in_degree[n] = n 的、存在于节点集中的依赖数（缺失依赖单独标记，不计入）
  std::unordered_map<std::string, int> in_degree;
  // 反向邻接：dep -> 依赖它的节点列表
  std::unordered_map<std::string, std::vector<std::string>> dependents;
  for (const auto& n : nodes) {
    in_degree[n] = 0;
    dependents.emplace(n, std::vector<std::string>{});
  }
  std::unordered_map<std::string, std::string> missing_reason;  // node -> 首个缺失依赖
  for (const auto& n : nodes) {
    auto it = deps.find(n);
    if (it == deps.end()) continue;
    for (const auto& d : it->second) {
      if (d == n) continue;  // 自依赖忽略
      if (!node_set.count(d)) {
        if (missing_reason.find(n) == missing_reason.end()) missing_reason[n] = d;
        continue;
      }
      in_degree[n]++;
      dependents[d].push_back(n);
    }
  }

  // 就绪集合用 std::set 保持字母序 → 同层节点确定性平局
  std::set<std::string> ready;
  for (const auto& n : nodes) {
    if (in_degree[n] == 0 && missing_reason.find(n) == missing_reason.end()) {
      ready.insert(n);
    }
  }

  TopologyOrder result;
  while (!ready.empty()) {
    auto it = ready.begin();
    std::string n = *it;
    ready.erase(it);
    result.order.push_back(n);
    for (const auto& dep_of : dependents[n]) {
      if (--in_degree[dep_of] == 0 &&
          missing_reason.find(dep_of) == missing_reason.end()) {
        ready.insert(dep_of);
      }
    }
  }

  // 未进入 order 的节点：缺失依赖 或 成环
  std::unordered_set<std::string> ordered(result.order.begin(), result.order.end());
  for (const auto& n : nodes) {
    if (ordered.count(n)) continue;
    auto mit = missing_reason.find(n);
    if (mit != missing_reason.end()) {
      result.skipped.push_back({n, "missing dependency: " + mit->second});
    } else {
      result.skipped.push_back({n, "dependency cycle detected"});
    }
  }
  return result;
}

PluginRegistry::~PluginRegistry() = default;

} // namespace appfw
