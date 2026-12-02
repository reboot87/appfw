#pragma once

#include <foundation/foundation_api.h>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <type_traits>
#include <utility>

namespace appfw {

// 固定大小线程池：submit 提交可调用对象，返回 std::future 取结果。
// 任务抛出的异常被 packaged_task 捕获并经 future 传播，不会终止工作线程。
// 析构时停止接受新任务、跑完已入队任务并 join 所有工作线程。
class APPFW_API ThreadPool {
public:
  explicit ThreadPool(std::size_t threadCount);
  ~ThreadPool();

  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;

  template <typename F>
  auto submit(F&& fn) -> std::future<std::invoke_result_t<F>> {
    using R = std::invoke_result_t<F>;
    auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(fn));
    std::future<R> future = task->get_future();
    enqueue([task] { (*task)(); });
    return future;
  }

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;

  void enqueue(std::function<void()> task);
};

} // namespace appfw
