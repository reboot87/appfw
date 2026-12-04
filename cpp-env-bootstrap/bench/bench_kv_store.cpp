// KV 存储基准：内存后端（始终可用）+ SQLite 后端（APPFW_HAS_SQLITE 时）。
// 覆盖 put / get / list 三条常用路径。
#include <benchmark/benchmark.h>
#include <foundation/kv_store.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#ifdef APPFW_HAS_SQLITE
#include <foundation/id.h>

#include <filesystem>
#include <system_error>
#endif

namespace {

constexpr int kKeySpace = 1024;

std::string makeKey(int i) { return "key_" + std::to_string(i); }
std::string makeValue(std::size_t size) { return std::string(size, 'v'); }

} // namespace

// ===== 内存后端 =====

static void BM_KvMemory_Put(benchmark::State& state) {
  auto store = appfw::createMemoryKvStore();
  if (!store) {
    state.SkipWithError("createMemoryKvStore returned null");
    return;
  }
  const std::string value = makeValue(static_cast<std::size_t>(state.range(0)));
  appfw::Error error;
  int key = 0;
  for (auto _ : state) {
    (void)store->put(makeKey(key++ % kKeySpace), value, error);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(value.size()));
}
BENCHMARK(BM_KvMemory_Put)->Arg(16)->Arg(256)->Arg(4096);

static void BM_KvMemory_Get(benchmark::State& state) {
  auto store = appfw::createMemoryKvStore();
  if (!store) {
    state.SkipWithError("createMemoryKvStore returned null");
    return;
  }
  const std::string value = makeValue(static_cast<std::size_t>(state.range(0)));
  appfw::Error error;
  for (int i = 0; i < kKeySpace; ++i) {
    (void)store->put(makeKey(i), value, error);
  }
  int key = 0;
  for (auto _ : state) {
    auto result = store->get(makeKey(key++ % kKeySpace));
    benchmark::DoNotOptimize(result);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(value.size()));
}
BENCHMARK(BM_KvMemory_Get)->Arg(16)->Arg(256)->Arg(4096);

static void BM_KvMemory_List(benchmark::State& state) {
  auto store = appfw::createMemoryKvStore();
  if (!store) {
    state.SkipWithError("createMemoryKvStore returned null");
    return;
  }
  const std::string value = makeValue(64);
  appfw::Error error;
  for (int i = 0; i < kKeySpace; ++i) {
    (void)store->put(makeKey(i), value, error);
  }
  std::vector<appfw::KvEntry> entries;
  for (auto _ : state) {
    entries.clear();
    (void)store->list("key_", entries, error);
    benchmark::DoNotOptimize(entries);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_KvMemory_List);

// ===== SQLite 后端（编译期门控） =====
#ifdef APPFW_HAS_SQLITE
namespace {

std::filesystem::path tempDbPath() {
  const std::string name = "appfw-bench-kv-" + appfw::newUuid() + ".db";
  return std::filesystem::temp_directory_path() / name;
}

} // namespace

static void BM_KvSqlite_Put(benchmark::State& state) {
  const std::filesystem::path path = tempDbPath();
  appfw::Error error;
  auto store = appfw::createSqliteKvStore(path.u8string(), error);
  if (!store) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
    state.SkipWithError("createSqliteKvStore failed");
    return;
  }
  const std::string value = makeValue(static_cast<std::size_t>(state.range(0)));
  int key = 0;
  for (auto _ : state) {
    (void)store->put(makeKey(key++ % kKeySpace), value, error);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(value.size()));
  store.reset(); // Windows 下先关闭数据库再删文件
  std::error_code ec;
  std::filesystem::remove(path, ec);
}
BENCHMARK(BM_KvSqlite_Put)->Arg(16)->Arg(256);

static void BM_KvSqlite_Get(benchmark::State& state) {
  const std::filesystem::path path = tempDbPath();
  appfw::Error error;
  auto store = appfw::createSqliteKvStore(path.u8string(), error);
  if (!store) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
    state.SkipWithError("createSqliteKvStore failed");
    return;
  }
  const std::string value = makeValue(static_cast<std::size_t>(state.range(0)));
  for (int i = 0; i < kKeySpace; ++i) {
    (void)store->put(makeKey(i), value, error);
  }
  int key = 0;
  for (auto _ : state) {
    auto result = store->get(makeKey(key++ % kKeySpace));
    benchmark::DoNotOptimize(result);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(value.size()));
  store.reset();
  std::error_code ec;
  std::filesystem::remove(path, ec);
}
BENCHMARK(BM_KvSqlite_Get)->Arg(16)->Arg(256);
#endif // APPFW_HAS_SQLITE

BENCHMARK_MAIN();
