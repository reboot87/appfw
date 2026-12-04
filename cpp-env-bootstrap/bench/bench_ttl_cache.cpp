// TTL-LRU 缓存基准：命中 / 未命中 / 过期 / 容量淘汰 / 读写混合。
// TtlLruCache 是 header-only 模板，任何构建配置下都可用。
#include <benchmark/benchmark.h>
#include <foundation/ttl_cache.h>

#include <chrono>
#include <cstddef>
#include <string>

namespace {

using Cache = appfw::TtlLruCache<int, std::string>;

constexpr std::size_t kCapacity = 1024;
constexpr int kKeys = 512;

void fill(Cache& cache) {
  for (int i = 0; i < kKeys; ++i) {
    cache.put(i, std::string("value_") + std::to_string(i));
  }
}

} // namespace

// 命中路径：固定 key 空间内轮转查询。
static void BM_TtlCache_GetHit(benchmark::State& state) {
  Cache cache(kCapacity, std::chrono::seconds(60));
  fill(cache);
  int key = 0;
  for (auto _ : state) {
    auto value = cache.get(key++ % kKeys);
    benchmark::DoNotOptimize(value);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TtlCache_GetHit);

// 未命中路径：查询 key 空间之外的 key。
static void BM_TtlCache_GetMiss(benchmark::State& state) {
  Cache cache(kCapacity, std::chrono::seconds(60));
  fill(cache);
  int key = 0;
  for (auto _ : state) {
    auto value = cache.get(100000 + key++);
    benchmark::DoNotOptimize(value);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TtlCache_GetMiss);

// 容量淘汰路径：持续写入超过 capacity 的 key，强制 LRU 淘汰。
static void BM_TtlCache_PutEvict(benchmark::State& state) {
  Cache cache(kCapacity, std::chrono::seconds(60));
  int key = 0;
  for (auto _ : state) {
    cache.put(key++, "v");
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TtlCache_PutEvict);

// 过期路径：ttl=0，写入后立刻读取必然走「过期清除」分支。
static void BM_TtlCache_PutThenExpiredGet(benchmark::State& state) {
  Cache cache(kCapacity, std::chrono::milliseconds(0));
  int key = 0;
  for (auto _ : state) {
    cache.put(key, "v");
    auto value = cache.get(key);
    benchmark::DoNotOptimize(value);
    ++key;
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TtlCache_PutThenExpiredGet);

// 读写混合扫参：readPercent 越高越接近读多写少。
static void BM_TtlCache_Mixed(benchmark::State& state) {
  const int readPercent = static_cast<int>(state.range(0));
  Cache cache(kCapacity, std::chrono::seconds(60));
  fill(cache);
  int op = 0;
  for (auto _ : state) {
    const int key = op % kKeys;
    if ((op % 100) < readPercent) {
      auto value = cache.get(key);
      benchmark::DoNotOptimize(value);
    } else {
      cache.put(key, "v");
    }
    ++op;
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TtlCache_Mixed)->Arg(50)->Arg(90)->Arg(100);

BENCHMARK_MAIN();
