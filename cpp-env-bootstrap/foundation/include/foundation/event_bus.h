#pragma once
#include <foundation/foundation_api.h>
#include <string>
#include <functional>
#include <vector>
#include <memory>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <unordered_map>
#include <cstdint>

namespace appfw {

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
class APPFW_API EventBus {
public:
  using Handler = std::function<void(const std::string& payload)>;
  // 通配订阅：收到任意 topic 的事件，回调同时拿到 topic 与 payload。
  // 用于跨进程桥接（需要知道原始 topic 才能转发）等场景。
  using WildcardHandler = std::function<void(const std::string& topic, const std::string& payload)>;
  using SubscriptionId = std::uint64_t;

  EventBus();
  ~EventBus();

  EventBus(const EventBus&) = delete;
  EventBus& operator=(const EventBus&) = delete;

  // 订阅并返回订阅 id，用于 unsubscribe 精确取消。
  // 只 clear(topic) 无法取消"某一个"订阅；插件卸载时必须能单独摘掉自己的
  // handler —— 否则 EventBus 里还留着指向插件 DLL 代码的 std::function，
  // 一旦插件先于 EventBus 卸载，析构/调用就会跳进已卸载内存。
  SubscriptionId subscribe(const std::string& topic, Handler handler);

  // 订阅所有 topic（通配），返回 id；用 unsubscribe("*", id) 取消。
  // 通配 handler 与精确 topic handler 独立：clear(topic) 不影响通配订阅。
  SubscriptionId subscribeAll(WildcardHandler handler);

  // 取消由 subscribe 返回的单个订阅；id 不存在时无操作，线程安全。
  // topic 为 "*" 时取消由 subscribeAll 返回的通配订阅。
  void unsubscribe(const std::string& topic, SubscriptionId id);

  // 异步投递：立即返回，handler 在 EventBus 工作线程执行
  void publish(const std::string& topic, const std::string& payload);

  // 阻塞等待：直到所有已 publish 的事件都派发完毕。
  // 若在工作线程（handler 内）调用，会直接返回，避免等待自己造成死锁。
  void flush();

  // 取消某个 topic 的所有订阅
  void clear(const std::string& topic);

private:
  struct Event {
    std::string topic;
    std::string payload;
  };

  struct Impl {
    struct Entry {
      SubscriptionId id;
      Handler handler;
    };
    struct WildcardEntry {
      SubscriptionId id;
      WildcardHandler handler;
    };
    std::unordered_map<std::string, std::vector<Entry>> handlers;
    std::vector<WildcardEntry> wildcards;  // subscribeAll 订阅，不受 clear(topic) 影响
    SubscriptionId next_id = 1;          // 受 mutex 保护
    std::vector<Event> pending;
    size_t in_flight = 0;                // 正在执行 handler 的批次计数
    std::mutex mutex;
    std::condition_variable cv;
    std::condition_variable done_cv;     // 用于 flush() 等待：pending.empty && in_flight == 0
    bool stop = false;
    // 声明顺序很关键：worker_id 必须先于 worker 构造。
    // run() 在 worker 线程启动后会立刻写 worker_id；若 worker 在前，
    // 线程可能在 worker_id 构造完成前就写它 → UB。
    std::thread::id worker_id;           // 工作线程 id，用于检测 handler 内 flush 自死锁
    std::thread worker;

    Impl();
    ~Impl();

    void run();
  };

  // 用 shared_ptr 而非 unique_ptr：worker 线程会持有 Impl 的 shared_ptr，
  // 因此即便 EventBus 在 handler（worker 线程）内被销毁，Impl 也会活到
  // run() 退出之后，使"析构时 detach 而非 join 自身"是安全的（不会 UAF）。
  std::shared_ptr<Impl> impl_;
};

} // namespace appfw
