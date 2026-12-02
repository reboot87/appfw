#include <foundation/thread_pool.h>

#include <condition_variable>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace appfw {

struct ThreadPool::Impl {
  std::vector<std::thread> workers;
  std::queue<std::function<void()>> tasks;
  std::mutex mutex;
  std::condition_variable cv;
  bool stop = false;

  void workerLoop() {
    for (;;) {
      std::function<void()> task;
      {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return stop || !tasks.empty(); });
        if (stop && tasks.empty()) return;
        task = std::move(tasks.front());
        tasks.pop();
      }
      task(); // packaged_task 内部捕获异常
    }
  }
};

ThreadPool::ThreadPool(std::size_t threadCount) : impl_(std::make_unique<Impl>()) {
  if (threadCount == 0) threadCount = 1;
  impl_->workers.reserve(threadCount);
  for (std::size_t i = 0; i < threadCount; ++i) {
    impl_->workers.emplace_back([this] { impl_->workerLoop(); });
  }
}

ThreadPool::~ThreadPool() {
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->stop = true;
  }
  impl_->cv.notify_all();
  for (auto& worker : impl_->workers) {
    if (worker.joinable()) worker.join();
  }
}

void ThreadPool::enqueue(std::function<void()> task) {
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->stop) return; // 停止后丢弃新任务（future 将 broken_promise）
    impl_->tasks.push(std::move(task));
  }
  impl_->cv.notify_one();
}

} // namespace appfw
