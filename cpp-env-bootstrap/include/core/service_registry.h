#pragma once
#include <core/core_api.h>
#include <string>
#include <unordered_map>
#include <memory>
#include <type_traits>

namespace core {

// 服务注册表：插件之间解耦通信的中枢，core 统一持有所有权
class CORE_API ServiceRegistry {
public:
  template <class Interface>
  Interface* acquire(const std::string& name) {
    auto it = services_.find(name);
    if (it == services_.end()) return nullptr;
    return static_cast<Interface*>(it->second.get());
  }

  template <class Interface, class Impl>
  void registerService(const std::string& name, std::unique_ptr<Impl> impl) {
    static_assert(std::is_base_of_v<Interface, Impl>, "Impl must derive from Interface");
    services_[name] = std::shared_ptr<void>(std::move(impl));
  }

  void releaseService(const std::string& name) { services_.erase(name); }
  bool has(const std::string& name) const { return services_.count(name) > 0; }

private:
  std::unordered_map<std::string, std::shared_ptr<void>> services_;
};

} // namespace core
