#pragma once
#include <core/core_api.h>
#include <string>
#include <unordered_map>
#include <memory>
#include <type_traits>
#include <typeinfo>
#include <typeindex>

namespace core {

// 服务注册表：插件之间解耦通信的中枢，core 统一持有所有权
//
// 类型安全：registerService<Interface> 时记录 Interface 的 type_index，
// acquire<Interface> 时校验类型键。不匹配则返回 nullptr，不会 silent UB。
// std::type_index 是跨编译器标准设施，比 typeid(...).name()（实现细节字符串）
// 更可靠、更高效（hash 比较而非 string compare）。
class CORE_API ServiceRegistry {
public:
  template <class Interface>
  Interface* acquire(const std::string& name) {
    auto it = services_.find(name);
    if (it == services_.end()) return nullptr;
    if (it->second.type_key != std::type_index(typeid(Interface))) return nullptr;
    return static_cast<Interface*>(it->second.ptr.get());
  }

  template <class Interface, class Impl>
  void registerService(const std::string& name, std::unique_ptr<Impl> impl) {
    static_assert(std::is_base_of<Interface, Impl>::value,
                  "Impl must derive from Interface");
    ServiceEntry entry{
      std::shared_ptr<void>(std::move(impl)),
      std::type_index(typeid(Interface))
    };
    services_.insert_or_assign(name, std::move(entry));
  }

  void releaseService(const std::string& name) { services_.erase(name); }
  bool has(const std::string& name) const { return services_.count(name) > 0; }

private:
  struct ServiceEntry {
    std::shared_ptr<void> ptr;
    std::type_index type_key;
  };

  std::unordered_map<std::string, ServiceEntry> services_;
};

} // namespace core
