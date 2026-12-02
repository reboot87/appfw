#pragma once
#include <foundation/foundation_api.h>
#include <memory>
#include <mutex>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>
#include <utility>

namespace appfw {

// 服务注册表：按【接口类型】索引的类型化服务容器。
//
// 设计参考主流实现：
//   - OSGi：registerService(interfaceClass, impl)，按接口 Class 注册/查找；
//   - .NET DI / Chromium KeyedService：按类型键 + 泛型 GetService<T>()。
// 它们都不使用"字符串名字 -> void* 裸指针"的异构容器。
//
// 关键点（这也是之前"多重继承指针偏移"问题的根治法）：
//   registerService<T> 接收的就是 shared_ptr<T>（T 即接口类型）。调用方把
//   shared_ptr<Derived> 转成 shared_ptr<Interface> 时，标准库已经按实际布局
//   完成了基类指针偏移（多继承/虚继承都对）。这里只做 shared_ptr<T> →
//   shared_ptr<void> 的类型擦除，get() 仍是同一个 Interface 子对象地址，
//   取用时是恒等转换 —— 不存在"对 void* 做 static_cast 不补偏移"的隐患。
//
// 线程安全：所有对内部 map 的读写都加 mutex；替换/移除服务时旧对象的
// shared_ptr 先 move 到局部，出锁后再析构，避免旧服务析构重入注册表死锁。
//
// 取用方式：
//   - getService<T>()        返回借用裸指针（零开销）；对象生命周期归注册表。
//   - getServiceShared<T>()  返回共享所有权的 shared_ptr；调用方持有期间不会析构。
class APPFW_API ServiceRegistry {
public:
  template <class T>
  void registerService(std::shared_ptr<T> service) {
    // 锁外做类型擦除：shared_ptr<T> -> shared_ptr<void> 复用同一控制块，
    // get() 仍是 T*（接口子对象地址），删除时按 T 正确释放。
    std::shared_ptr<void> erased(service);
    std::shared_ptr<void> old;   // 被覆盖的旧服务，出锁后析构
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto& slot = services_[std::type_index(typeid(T))];
      old = std::move(slot);
      slot = std::move(erased);
    }
  }

  // 便捷：内部 make_shared。要求 T 可直接构造。
  template <class T, class... Args>
  void emplaceService(Args&&... args) {
    registerService<T>(std::make_shared<T>(std::forward<Args>(args)...));
  }

  template <class T>
  T* getService() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = services_.find(std::type_index(typeid(T)));
    if (it == services_.end() || !it->second) return nullptr;
    // 存的就是 T*（注册时 shared_ptr<T> 的子对象地址），恒等转换
    return static_cast<T*>(it->second.get());
  }

  template <class T>
  std::shared_ptr<T> getServiceShared() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = services_.find(std::type_index(typeid(T)));
    if (it == services_.end() || !it->second) return nullptr;
    return std::shared_ptr<T>(it->second, static_cast<T*>(it->second.get()));
  }

  template <class T>
  bool hasService() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = services_.find(std::type_index(typeid(T)));
    return it != services_.end() && static_cast<bool>(it->second);
  }

  template <class T>
  void removeService() {
    std::shared_ptr<void> old;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = services_.find(std::type_index(typeid(T)));
      if (it == services_.end()) return;
      old = std::move(it->second);
      services_.erase(it);
    }
    // old 在此析构（不持锁）
  }

private:
  mutable std::mutex mutex_;
  std::unordered_map<std::type_index, std::shared_ptr<void>> services_;
};

} // namespace appfw
