// RPC NDJSON 编解码基准：handle() 全链路 —— 文本解析 → 分发 → 响应序列化。
// 与 bench_json_rpc（已解析 json 的纯分发）配对，可分离「解析/序列化」与「路由」成本。
// 仅在 APPFW_USE_NLOHMANN=ON 时由 bench/CMakeLists.txt 注册。
#include <benchmark/benchmark.h>
#include <foundation/json_rpc.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace {

// 构造一条单行 JSON-RPC 报文（与 rpc_transport 的 NDJSON 帧格式一致）。
std::string makeLine(int payloadBytes, bool notification) {
  std::string line =
      notification
          ? "{\"jsonrpc\":\"2.0\",\"method\":\"echo\",\"params\":{\"data\":\""
          : "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"echo\",\"params\":{\"data\":\"";
  line.append(static_cast<std::size_t>(payloadBytes), 'x');
  line += "\"}}";
  return line;
}

} // namespace

// 请求/响应全链路：parse + dispatch + dump。
static void BM_RpcCodec_HandleRequest(benchmark::State& state) {
  appfw::JsonRpcDispatcher dispatcher;
  dispatcher.registerMethod("echo",
                            [](const appfw::json& params) { return params; });
  const std::string request = makeLine(static_cast<int>(state.range(0)), false);
  for (auto _ : state) {
    std::string response = dispatcher.handle(request);
    benchmark::DoNotOptimize(response);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(request.size()));
}
BENCHMARK(BM_RpcCodec_HandleRequest)->Arg(0)->Arg(16)->Arg(256)->Arg(4096);

// 纯 notification：只 parse + dispatch，不构造响应文本（handle 返回空串）。
static void BM_RpcCodec_HandleNotification(benchmark::State& state) {
  appfw::JsonRpcDispatcher dispatcher;
  dispatcher.registerMethod("echo",
                            [](const appfw::json& params) { return params; });
  const std::string notification =
      makeLine(static_cast<int>(state.range(0)), true);
  for (auto _ : state) {
    std::string response = dispatcher.handle(notification);
    benchmark::DoNotOptimize(response);
  }
  state.SetBytesProcessed(state.iterations() *
                          static_cast<std::int64_t>(notification.size()));
}
BENCHMARK(BM_RpcCodec_HandleNotification)->Arg(0)->Arg(256);

BENCHMARK_MAIN();
