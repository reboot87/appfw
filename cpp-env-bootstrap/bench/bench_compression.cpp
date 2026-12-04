// 压缩基准：gzip 压缩 / 解压，区分可压缩（全 'a'）与不可压缩（伪随机）数据。
// 仅在 APPFW_USE_ZLIB=ON 时注册。
#include <benchmark/benchmark.h>
#include <foundation/compression.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace {

std::string makeCompressible(std::size_t size) { return std::string(size, 'a'); }

std::string makeIncompressible(std::size_t size) {
  std::string out(size, '\0');
  std::uint32_t x = 2463534242u; // xorshift32 种子
  for (auto& c : out) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    c = static_cast<char>(x & 0xFFu);
  }
  return out;
}

} // namespace

static void BM_GzipCompress_Compressible(benchmark::State& state) {
  const std::string input =
      makeCompressible(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    auto output = appfw::gzipCompress(input);
    benchmark::DoNotOptimize(output);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(input.size()));
}
BENCHMARK(BM_GzipCompress_Compressible)->Arg(1024)->Arg(65536)->Arg(1048576);

static void BM_GzipCompress_Random(benchmark::State& state) {
  const std::string input =
      makeIncompressible(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    auto output = appfw::gzipCompress(input);
    benchmark::DoNotOptimize(output);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(input.size()));
}
BENCHMARK(BM_GzipCompress_Random)->Arg(1024)->Arg(65536)->Arg(1048576);

static void BM_GzipDecompress_Compressible(benchmark::State& state) {
  const std::string input =
      makeCompressible(static_cast<std::size_t>(state.range(0)));
  const auto compressed = appfw::gzipCompress(input);
  if (!compressed.ok()) {
    state.SkipWithError("gzipCompress unavailable");
    return;
  }
  const std::string blob = compressed.value();
  for (auto _ : state) {
    auto output = appfw::gzipDecompress(blob);
    benchmark::DoNotOptimize(output);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(input.size()));
}
BENCHMARK(BM_GzipDecompress_Compressible)->Arg(1024)->Arg(65536)->Arg(1048576);

static void BM_GzipDecompress_Random(benchmark::State& state) {
  const std::string input =
      makeIncompressible(static_cast<std::size_t>(state.range(0)));
  const auto compressed = appfw::gzipCompress(input);
  if (!compressed.ok()) {
    state.SkipWithError("gzipCompress unavailable");
    return;
  }
  const std::string blob = compressed.value();
  for (auto _ : state) {
    auto output = appfw::gzipDecompress(blob);
    benchmark::DoNotOptimize(output);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(input.size()));
}
BENCHMARK(BM_GzipDecompress_Random)->Arg(1024)->Arg(65536)->Arg(1048576);

BENCHMARK_MAIN();
