// 任务队列 / 线程池基准：投递吞吐、批量往返、并发生产者。
// 两者都是零第三方依赖（TaskQueue 为模板，ThreadPool 在 foundation 内）。
#include <benchmark/benchmark.h>
#include <foundation/task_queue.h>
#include <foundation/thread_pool.h>

#include <cstddef>
#include <future>
#include <vector>

// 单次 push + pop 往返。
static void BM_TaskQueue_PushPop(benchmark::State& state) {
  appfw::TaskQueue<int> queue;
  int value = 0;
  for (auto _ : state) {
    queue.push(value);
    auto out = queue.pop();
    benchmark::DoNotOptimize(out);
    ++value;
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TaskQueue_PushPop);

// 批量 push 后批量 pop，摊薄每次加锁/唤醒开销。
static void BM_TaskQueue_PushBatchPopBatch(benchmark::State& state) {
  constexpr int kBatch = 64;
  appfw::TaskQueue<int> queue;
  for (auto _ : state) {
    for (int i = 0; i < kBatch; ++i) {
      queue.push(i);
    }
    for (int i = 0; i < kBatch; ++i) {
      auto out = queue.pop();
      benchmark::DoNotOptimize(out);
    }
  }
  state.SetItemsProcessed(state.iterations() * kBatch * 2);
}
BENCHMARK(BM_TaskQueue_PushBatchPopBatch);

// submit 单个轻任务并等待完成（含 future 同步开销）。
static void BM_ThreadPool_SubmitWait(benchmark::State& state) {
  appfw::ThreadPool pool(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    auto future = pool.submit([] { return 42; });
    benchmark::DoNotOptimize(future.get());
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_ThreadPool_SubmitWait)->Arg(1)->Arg(2)->Arg(4)->Arg(8);

// 批量提交后统一等待：测批量吞吐。
static void BM_ThreadPool_SubmitBatchWait(benchmark::State& state) {
  constexpr int kBatch = 64;
  appfw::ThreadPool pool(static_cast<std::size_t>(state.range(0)));
  std::vector<std::future<int>> futures;
  futures.reserve(kBatch);
  for (auto _ : state) {
    for (int i = 0; i < kBatch; ++i) {
      futures.push_back(pool.submit([i] { return i; }));
    }
    for (auto& future : futures) {
      benchmark::DoNotOptimize(future.get());
    }
    futures.clear();
  }
  state.SetItemsProcessed(state.iterations() * kBatch);
}
BENCHMARK(BM_ThreadPool_SubmitBatchWait)->Arg(1)->Arg(2)->Arg(4)->Arg(8);

BENCHMARK_MAIN();
