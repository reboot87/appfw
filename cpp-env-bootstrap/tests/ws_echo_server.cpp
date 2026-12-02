#include <foundation/json.h>
#include <foundation/json_rpc.h>
#include <foundation/websocket.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

// 端到端冒烟用的最小引擎：WebSocket + JSON-RPC。
// 注册 ping->pong、shutdown->bye 并退出。只用 appfw 接口，不引用任何第三方。
int main() {
#if defined(APPFW_HAS_NLOHMANN) && defined(APPFW_HAS_IXWEBSOCKET)
  auto server = appfw::createWebSocketServer();
  appfw::JsonRpcDispatcher rpc;
  std::atomic<bool> stop{false};

  rpc.registerMethod("ping", [](const appfw::json&) { return appfw::json("pong"); });
  rpc.registerMethod("shutdown", [&stop](const appfw::json&) {
    stop = true;
    return appfw::json("bye");
  });

  const bool ok = server->listen(
      18923, [&server, &rpc](std::uint64_t id, const std::string& msg) {
        const std::string resp = rpc.handle(msg);
        if (!resp.empty()) server->send(id, resp);
      });
  if (!ok) {
    std::fprintf(stderr, "listen failed\n");
    return 2;
  }
  std::printf("READY\n");
  std::fflush(stdout);

  while (!stop.load()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  std::this_thread::sleep_for(std::chrono::milliseconds(200)); // 让 shutdown 响应发出
  server->close();
  return 0;
#else
  std::fprintf(stderr, "websocket/json disabled\n");
  return 3;
#endif
}
