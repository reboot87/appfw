// V3-6: 跨进程 RPC 端到端测试的辅助程序（测试专用，不链接 gtest）。
//
// 用法：
//   rpc_probe server <endpoint> <readyFile>
//       注册 add / echo / quit；createRpcServer + start；写 readyFile 通知父进程就绪；
//       阻塞处理请求；收到 quit 方法后 stop 并退出 0（超时退出 2）。
//   rpc_probe client <endpoint> <a> <b>
//       createRpcClient，call add{a,b}，打印结果到 stdout，退出 0/非0。
//
// 真实逻辑仅在 APPFW_HAS_NLOHMANN 下编译；桩构建不会注册此目标。
#include <foundation/rpc_transport.h>
#include <foundation/json_rpc.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

#ifdef APPFW_HAS_NLOHMANN

namespace {

void writeReady(const std::string& path) {
  std::ofstream f(path, std::ios::trunc);
  f << "ready\n";
}

int runServer(const std::string& endpoint, const std::string& readyFile) {
  std::atomic<bool> quit{false};
  appfw::JsonRpcDispatcher disp;
  disp.registerMethod("add", [](const appfw::json& p) {
    return appfw::json{{"sum", p["a"].get<int>() + p["b"].get<int>()}};
  });
  disp.registerMethod("echo", [](const appfw::json& p) { return p; });
  disp.registerMethod("quit", [&](const appfw::json&) {
    quit = true;
    return appfw::json{{"ok", true}};
  });

  appfw::Error err;
  auto server = appfw::createRpcServer(disp, endpoint, err);
  if (!server) {
    std::fprintf(stderr, "server create failed: %s\n", err.message.c_str());
    return 1;
  }
  if (!server->start(err)) {
    std::fprintf(stderr, "server start failed: %s\n", err.message.c_str());
    return 1;
  }
  writeReady(readyFile);

  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (!quit.load() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  server->stop();
  return quit.load() ? 0 : 2;
}

int runClient(const std::string& endpoint, int a, int b) {
  appfw::Error err;
  auto client = appfw::createRpcClient(endpoint, err);
  if (!client) {
    std::fprintf(stderr, "client connect failed: %s\n", err.message.c_str());
    return 1;
  }
  auto res = client->call("add", {{"a", a}, {"b", b}});
  if (!res.ok()) {
    std::fprintf(stderr, "call add failed: %s\n", res.error().message.c_str());
    return 1;
  }
  std::printf("%s\n", res.value().dump().c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr,
                 "usage: rpc_probe server <endpoint> <readyFile> | "
                 "client <endpoint> <a> <b>\n");
    return 64;
  }
  const std::string mode = argv[1];
  if (mode == "server" && argc == 4) {
    return runServer(argv[2], argv[3]);
  }
  if (mode == "client" && argc == 5) {
    return runClient(argv[2], std::atoi(argv[3]), std::atoi(argv[4]));
  }
  std::fprintf(stderr, "usage error\n");
  return 64;
}

#else  // !APPFW_HAS_NLOHMANN

int main(int, char**) {
  std::fprintf(stderr, "rpc_probe disabled (no JSON support)\n");
  return 1;
}

#endif  // APPFW_HAS_NLOHMANN
