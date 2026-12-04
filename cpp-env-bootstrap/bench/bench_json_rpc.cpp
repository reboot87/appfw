// JSON-RPC 分发基准：已解析 json 的纯分发开销（不含文本解析）。
// 仅在 APPFW_USE_NLOHMANN=ON 时由 bench/CMakeLists.txt 注册。
#include <benchmark/benchmark.h>
#include <foundation/json_rpc.h>

#include <cstddef>
#include <string>

namespace {

appfw::json makeRequest(int payloadBytes) {
  return appfw::json{
      {"jsonrpc", "2.0"},
      {"id", 1},
      {"method", "echo"},
      {"params",
       {{"data", std::string(static_cast<std::size_t>(payloadBytes), 'x')}}}};
}

} // namespace

// 命中已注册方法：验证 method 路由 + handler 调用 + 响应构造。
static void BM_JsonRpc_DispatchEcho(benchmark::State& state) {
  appfw::JsonRpcDispatcher dispatcher;
  dispatcher.registerMethod("echo",
                            [](const appfw::json& params) { return params; });
  const appfw::json request = makeRequest(static_cast<int>(state.range(0)));
  for (auto _ : state) {
    auto response = dispatcher.handleMessage(request);
    benchmark::DoNotOptimize(response);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_JsonRpc_DispatchEcho)->Arg(0)->Arg(16)->Arg(256)->Arg(4096);

// 方法不存在：验证 method-not-found 错误路径。
static void BM_JsonRpc_MethodNotFound(benchmark::State& state) {
  appfw::JsonRpcDispatcher dispatcher;
  dispatcher.registerMethod("echo",
                            [](const appfw::json& params) { return params; });
  appfw::json request = makeRequest(static_cast<int>(state.range(0)));
  request["method"] = "missing";
  for (auto _ : state) {
    auto response = dispatcher.handleMessage(request);
    benchmark::DoNotOptimize(response);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_JsonRpc_MethodNotFound)->Arg(0)->Arg(256);

// notification（无 id）：不需要构造响应。
static void BM_JsonRpc_Notification(benchmark::State& state) {
  appfw::JsonRpcDispatcher dispatcher;
  dispatcher.registerMethod("echo",
                            [](const appfw::json& params) { return params; });
  appfw::json notification = makeRequest(static_cast<int>(state.range(0)));
  notification.erase("id");
  for (auto _ : state) {
    auto response = dispatcher.handleMessage(notification);
    benchmark::DoNotOptimize(response);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_JsonRpc_Notification)->Arg(0)->Arg(256);

BENCHMARK_MAIN();
