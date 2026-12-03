#include <foundation/event_bus.h>
#include <algorithm>

namespace appfw {

// ===== EventBus =====

EventBus::Impl::Impl() = default;

// 线程的 join/detach 由 ~EventBus 负责；此处 Impl 被销毁时 worker 必然已
// joinable == false（~EventBus 已 join 或在自身线程 detach）。故默认析构即可。
EventBus::Impl::~Impl() = default;

void EventBus::Impl::run() {
  {
    std::lock_guard<std::mutex> lock(mutex);
    worker_id = std::this_thread::get_id();
  }
  while (true) {
    std::vector<Event> batch;
    bool should_stop = false;

    {
      std::unique_lock<std::mutex> lock(mutex);
      cv.wait(lock, [&] { return !pending.empty() || stop; });

      // 把队列整体换出锁外执行 —— handler 可能耗时长、也可能递归 publish。
      // 用 swap 而不是 move：move 后的 vector 状态只是"有效但未指定"，
      // 依赖它为空并不符合标准；swap 后 pending 保证为空。
      batch.swap(pending);
      if (!batch.empty()) in_flight++;  // 标记这批开始执行

      if (stop && batch.empty()) {
        should_stop = true;  // 空队列 + stop → 立刻退出循环
      }
    }

    for (auto& e : batch) {
      // 每次派发也要短暂加锁找 handlers（subscribe/unsubscribe/clear 会改 handlers）
      std::vector<EventBus::Handler> copy;
      std::vector<EventBus::WildcardHandler> wild;
      {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = handlers.find(e.topic);
        if (it != handlers.end()) {
          copy.reserve(it->second.size());
          for (const auto& entry : it->second) copy.push_back(entry.handler);
        }
        wild.reserve(wildcards.size());
        for (const auto& entry : wildcards) wild.push_back(entry.handler);
      }
      for (auto& h : copy) {
        try { h(e.payload); } catch (...) { /* 吞掉 handler 异常，不让一个坏 handler 杀了总线 */ }
      }
      for (auto& h : wild) {
        try { h(e.topic, e.payload); } catch (...) { /* 通配 handler 异常同样隔离 */ }
      }
    }

    // 这批 handler 全执行完了 → in_flight--，通知可能在等的 flush()
    // 注意：只有 batch 非空时才 -- —— 条件 ++ / 条件 -- 对称，
    // 否则 stop && pending 空时 0-- 下溢 size_t → flush 永远等不到
    if (!batch.empty()) {
      std::lock_guard<std::mutex> lock(mutex);
      in_flight--;
      if (pending.empty() && in_flight == 0) done_cv.notify_all();
    }

    if (should_stop) break;
  }
}

EventBus::EventBus() : impl_(std::make_shared<Impl>()) {
  // worker 线程捕获 Impl 的 shared_ptr：即使 EventBus 在 handler 内被销毁，
  // Impl（及其状态）也会活到 run() 返回之后，detach 因此是安全的。
  auto self = impl_;
  impl_->worker = std::thread([self] { self->run(); });
}

EventBus::~EventBus() {
  // 先 drain 完队列（在 worker 线程内调用会立即返回）
  flush();
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->stop = true;
  }
  // 必须同时 notify cv（唤醒 worker）和 done_cv（唤醒可能在 flush() 等待的线程）
  impl_->cv.notify_all();
  impl_->done_cv.notify_all();
  if (impl_->worker.joinable()) {
    if (impl_->worker.get_id() == std::this_thread::get_id()) {
      // 在 handler（worker 线程）内销毁 EventBus：不能 join 自身，detach。
      // run() 持有 impl_ 的 shared_ptr，会安全跑完并自行释放。
      impl_->worker.detach();
    } else {
      impl_->worker.join();
    }
  }
}

EventBus::SubscriptionId EventBus::subscribe(const std::string& topic, Handler handler) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  SubscriptionId id = impl_->next_id++;
  impl_->handlers[topic].push_back(Impl::Entry{id, std::move(handler)});
  return id;
}

EventBus::SubscriptionId EventBus::subscribeAll(WildcardHandler handler) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  SubscriptionId id = impl_->next_id++;
  impl_->wildcards.push_back(Impl::WildcardEntry{id, std::move(handler)});
  return id;
}

void EventBus::unsubscribe(const std::string& topic, SubscriptionId id) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (topic == "*") {
    auto& vec = impl_->wildcards;
    vec.erase(std::remove_if(vec.begin(), vec.end(),
                             [id](const Impl::WildcardEntry& e) { return e.id == id; }),
              vec.end());
    return;
  }
  auto it = impl_->handlers.find(topic);
  if (it == impl_->handlers.end()) return;
  auto& vec = it->second;
  vec.erase(std::remove_if(vec.begin(), vec.end(),
                           [id](const Impl::Entry& e) { return e.id == id; }),
            vec.end());
  if (vec.empty()) impl_->handlers.erase(it);
}

void EventBus::publish(const std::string& topic, const std::string& payload) {
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->pending.push_back({topic, payload});
  }
  // notify 放在锁外：避免被唤醒的 worker 立刻又阻塞在 mutex 上（虚假唤醒/惊群）
  impl_->cv.notify_one();
}

void EventBus::flush() {
  std::unique_lock<std::mutex> lock(impl_->mutex);
  // 从工作线程（即 handler 内部）调用 flush() 会等待自己执行完 → 永久死锁。
  // 此时直接返回：无法"等待自己"，也无需等待，调用方本就在派发链路上。
  if (std::this_thread::get_id() == impl_->worker_id) return;
  // 必须同时满足：队列为空 **且** 没有正在执行的 handler
  // 否则 handler 内部递归 publish 后 pending 又被填满，in_flight > 0
  impl_->done_cv.wait(lock, [&] {
    return impl_->pending.empty() && impl_->in_flight == 0;
  });
}

void EventBus::clear(const std::string& topic) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->handlers.erase(topic);
}

} // namespace appfw
