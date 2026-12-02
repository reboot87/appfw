#include <foundation/event_bus.h>
#include <benchmark/benchmark.h>
#include <atomic>
#include <vector>
#include <thread>
#include <string>
#include <mutex>

// ===== 辅助：构造测试 payload（注意：这里会做一次字符串分配，
// 属于被测量开销的一部分；如果需要零分配基准请改用预分配的字符串池） =====

static std::string make_payload(int i) {
  return std::string("payload_") + std::to_string(i);
}

// ===== Benchmark 1: 单线程 publish 吞吐（空 handler，flush 后计数） =====
// 测 EventBus 的队列 + mutex + condition_variable 开销

static void BM_Publish_NoHandler(benchmark::State& state) {
  appfw::EventBus bus;
  const std::string topic = "t";

  int n = 0;
  for (auto _ : state) {
    bus.publish(topic, make_payload(n++));
    // 必须周期性 drain：publish 只入队不执行，若整轮不 flush，
    // pending 会随迭代数无界增长 → 长时间跑直接 OOM。
    if ((n & 1023) == 0) bus.flush();
  }
  bus.flush();
  state.SetItemsProcessed(n);
}
BENCHMARK(BM_Publish_NoHandler);

// ===== Benchmark 2: 单线程 publish + flush 闭环吞吐 =====
// 测完整一次"投递 + 等待执行"的平均开销

static void BM_PublishFlushLoop(benchmark::State& state) {
  appfw::EventBus bus;
  std::atomic<int> called{0};
  bus.subscribe("t", [&](const std::string&) { called++; });

  int n = 0;
  for (auto _ : state) {
    bus.publish("t", make_payload(n++));
    bus.flush();
  }
  state.SetItemsProcessed(called.load());
}
BENCHMARK(BM_PublishFlushLoop);

// ===== Benchmark 3: 同 topic handler 数量扫参 =====
// handlers 越多，每次 publish/flush 的 handler 拷贝 + 调用开销越大
static void BM_PublishFlush_MultiHandlers(benchmark::State& state) {
  const int num_handlers = static_cast<int>(state.range(0));

  appfw::EventBus bus;
  std::atomic<int> total_called{0};
  for (int i = 0; i < num_handlers; i++) {
    bus.subscribe("t", [&](const std::string&) { total_called++; });
  }

  int n = 0;
  for (auto _ : state) {
    bus.publish("t", make_payload(n++));
    bus.flush();
  }
  state.SetItemsProcessed(total_called.load());
}
BENCHMARK(BM_PublishFlush_MultiHandlers)
  ->Arg(1)
  ->Arg(2)
  ->Arg(4)
  ->Arg(8)
  ->Arg(16);

// ===== Benchmark 4: topic 数量扫参（固定 handler 1 个/topic，publish 均匀分布） =====
// 单 topic 热点 vs 多 topic 扇出，测 handlers map 查找开销
static void BM_PublishFlush_ManyTopics(benchmark::State& state) {
  const int num_topics = static_cast<int>(state.range(0));

  appfw::EventBus bus;
  std::atomic<int> called{0};
  for (int i = 0; i < num_topics; i++) {
    bus.subscribe("t" + std::to_string(i), [&](const std::string&) { called++; });
  }

  int n = 0;
  for (auto _ : state) {
    bus.publish("t" + std::to_string(n % num_topics), make_payload(n));
    n++;
    bus.flush();
  }
  state.SetItemsProcessed(called.load());
}
BENCHMARK(BM_PublishFlush_ManyTopics)
  ->Arg(1)       // 单热点 topic
  ->Arg(10)
  ->Arg(100)
  ->Arg(1000);

// ===== Benchmark 5: 并发 publish（N 个生产者线程，单 topic） =====
// 跑固定迭代次数，用 barrier 协调 start/end，state 只负责报告耗时

static void BM_ConcurrentPublish(benchmark::State& state) {
  const int num_threads = static_cast<int>(state.range(0));
  const int kItersPerThread = 50000;   // 每次迭代每个线程 publish 5w 条

  appfw::EventBus bus;
  std::atomic<int> called{0};
  bus.subscribe("t", [&](const std::string&) { called++; });

  for (auto _ : state) {
    std::atomic<bool> go{false};
    std::atomic<int> ready_count{0};
    std::vector<std::thread> producers;
    producers.reserve(num_threads);

    for (int t = 0; t < num_threads; t++) {
      producers.emplace_back([&] {
        ready_count++;
        while (!go.load()) std::this_thread::yield();
        for (int i = 0; i < kItersPerThread; i++) {
          bus.publish("t", make_payload(i));
        }
      });
    }

    // 等所有线程 ready 再一起发射
    while (ready_count.load() < num_threads) std::this_thread::yield();
    go.store(true);

    for (auto& th : producers) th.join();

    bus.flush();
  }

  state.SetItemsProcessed(called.load());
}
BENCHMARK(BM_ConcurrentPublish)
  ->Arg(1)
  ->Arg(2)
  ->Arg(4)
  ->Arg(8)
  ->Arg(16);

// ===== Benchmark 6: Handler 内部做个轻量 work（模拟真实业务 handler） =====
// 对比空 handler vs 有 work 的 handler，帮助判断瓶颈在 EventBus 还是在 handler
static void BM_PublishFlush_HandlerWithWork(benchmark::State& state) {
  const int work_iters = static_cast<int>(state.range(0));

  appfw::EventBus bus;
  std::atomic<int> called{0};

  bus.subscribe("t", [&](const std::string& p) {
    // 轻量 work：对 payload 做几次简单字符累加，防止被编译器消掉
    int sum = 0;
    for (int i = 0; i < work_iters; i++) {
      sum += p[i % p.size()];
    }
    benchmark::DoNotOptimize(sum);
    called++;
  });

  int n = 0;
  for (auto _ : state) {
    bus.publish("t", make_payload(n++));
    bus.flush();
  }
  state.SetItemsProcessed(called.load());
}
BENCHMARK(BM_PublishFlush_HandlerWithWork)
  ->Arg(0)    // 空 handler
  ->Arg(10)
  ->Arg(100)
  ->Arg(1000);

BENCHMARK_MAIN();
