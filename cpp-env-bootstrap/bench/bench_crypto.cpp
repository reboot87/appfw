// 加密原语基准：SHA-256 / HMAC-SHA256 / AES-256-GCM 加解密。
// 仅在 APPFW_USE_MBEDTLS=ON 时注册（关闭时函数为桩，跑出来无意义）。
#include <benchmark/benchmark.h>
#include <foundation/crypto.h>

#include <cstddef>
#include <cstdint>
#include <string>

static void BM_Crypto_Sha256(benchmark::State& state) {
  const std::string data(static_cast<std::size_t>(state.range(0)), 'a');
  for (auto _ : state) {
    auto digest = appfw::sha256(data);
    benchmark::DoNotOptimize(digest);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(data.size()));
}
BENCHMARK(BM_Crypto_Sha256)->Arg(64)->Arg(1024)->Arg(65536);

static void BM_Crypto_HmacSha256(benchmark::State& state) {
  const std::string key(32, 'k');
  const std::string data(static_cast<std::size_t>(state.range(0)), 'a');
  for (auto _ : state) {
    auto mac = appfw::hmacSha256(key, data);
    benchmark::DoNotOptimize(mac);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(data.size()));
}
BENCHMARK(BM_Crypto_HmacSha256)->Arg(64)->Arg(1024)->Arg(65536);

static void BM_Crypto_AesGcmEncrypt(benchmark::State& state) {
  const std::string key(appfw::kAes256KeySize, 'k');
  const std::string plaintext(static_cast<std::size_t>(state.range(0)), 'p');
  if (!appfw::aesGcmEncrypt(key, plaintext).ok()) {
    state.SkipWithError("AES-GCM unavailable");
    return;
  }
  for (auto _ : state) {
    auto blob = appfw::aesGcmEncrypt(key, plaintext);
    benchmark::DoNotOptimize(blob);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(plaintext.size()));
}
BENCHMARK(BM_Crypto_AesGcmEncrypt)->Arg(64)->Arg(1024)->Arg(65536);

static void BM_Crypto_AesGcmDecrypt(benchmark::State& state) {
  const std::string key(appfw::kAes256KeySize, 'k');
  const std::string plaintext(static_cast<std::size_t>(state.range(0)), 'p');
  const auto encrypted = appfw::aesGcmEncrypt(key, plaintext);
  if (!encrypted.ok()) {
    state.SkipWithError("AES-GCM unavailable");
    return;
  }
  const std::string blob = encrypted.value();
  for (auto _ : state) {
    auto decrypted = appfw::aesGcmDecrypt(key, blob);
    benchmark::DoNotOptimize(decrypted);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(plaintext.size()));
}
BENCHMARK(BM_Crypto_AesGcmDecrypt)->Arg(64)->Arg(1024)->Arg(65536);

BENCHMARK_MAIN();
