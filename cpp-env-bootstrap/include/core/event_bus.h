#pragma once
#include <core/core_api.h>
#include <string>
#include <functional>
#include <vector>
#include <memory>

namespace core {

// 事件总线：异步通知、插件间零直接依赖
class CORE_API EventBus {
public:
  using Handler = std::function<void(const std::string& payload)>;

  void subscribe(const std::string& topic, Handler handler);
  void publish(const std::string& topic, const std::string& payload);
  void clear(const std::string& topic);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace core
