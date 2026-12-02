#pragma once
#include <core/core_api.h>
#include <string>
#include <functional>
#include <vector>
#include <memory>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <unordered_map>

namespace core {

// 事件总线：异步发布订阅。
//
// - publish() 立即返回，事件被投递到内部队列，由专属工作线程依次派发 handler
// - subscribe() / clear() 线程安全，可在任意线程调用
// - flush() 阻塞直到当前队列清空、所有已 publish 事件派发完毕
// - 析构时自动 flush 并优雅停止工作线程
//
// 注意：handler 在 EventBus 工作线程内执行。handler 内部要注意
//   1) 耗时操作别太长，否则阻塞整个事件总线
//   2) 如果 handler 需要访问某个可能已销毁的对象，请用 weak_ptr 捕获
class CORE_API EventBus {
public:
  using Handler = std::function<void(const std::string& payload)>;

  EventBus();
  ~EventBus();

  EventBus(const EventBus&) = delete;
  EventBus& operator=(const EventBus&) = delete;

  void subscribe(const std::string& topic, Handler handler);

  // 异步投递：立即返回，handler 在 EventBus 工作线程执行
  void publish(const std::string& topic, const std::string& payload);

  // 阻塞等待：直到所有已 publish 的事件都派发完毕
  void flush();

  // 取消某个 topic 的所有订阅
  void clear(const std::string& topic);

private:
  struct Event {
    std::string topic;
    std::string payload;
  };

  struct Impl {
    std::unordered_map<std::string, std::vector<Handler>> handlers;
    std::vector<Event> pending;
    size_t in_flight = 0;                // 正在执行 handler 的批次计数
    std::mutex mutex;
    std::condition_variable cv;
    std::condition_variable done_cv;     // 用于 flush() 等待：pending.empty && in_flight == 0
    bool stop = false;
    std::thread worker;

    Impl();
    ~Impl();

    void run();
  };

  std::unique_ptr<Impl> impl_;
};

} // namespace core
