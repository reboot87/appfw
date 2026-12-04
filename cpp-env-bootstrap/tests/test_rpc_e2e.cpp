// V3-6: 真实跨进程 RPC 端到端测试。
// rpc_probe server 运行在独立 OS 进程，本测试进程作为 client 连接，
// 通过命名管道（Windows）/ Unix socket（POSIX）真实跨进程往返。
// 区别于 test_rpc_transport（同进程内双端点）：这里验证两个真实进程的 IPC。
//
// 仅在 APPFW_HAS_NLOHMANN 下编译；桩构建不注册此目标。
#include <foundation/rpc_transport.h>
#include <foundation/json_rpc.h>
#include <foundation/id.h>
#include <foundation/process.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#ifndef RPC_PROBE_PATH
#error "RPC_PROBE_PATH must be defined to locate rpc_probe"
#endif

using namespace std::chrono_literals;
namespace fs = std::filesystem;

#ifdef APPFW_HAS_NLOHMANN

namespace {

bool waitForFile(const fs::path& path, std::chrono::milliseconds timeout = 5000ms) {
  const auto end = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < end) {
    std::error_code ec;
    if (fs::exists(path, ec) && !ec) return true;
    std::this_thread::sleep_for(10ms);
  }
  return false;
}

}  // namespace

TEST(RpcE2E, CrossProcessAddRoundTrip) {
  const std::string endpoint =
      appfw::rpcEndpoint("rpc-e2e-" + appfw::newUuid());
  fs::path tmp = fs::temp_directory_path() / ("appfw-rpc-e2e-" + appfw::newUuid());
  std::error_code ec;
  fs::create_directories(tmp, ec);
  ASSERT_FALSE(ec) << ec.message();
  const fs::path readyFile = tmp / "ready";

  // 后台线程启动 server 子进程，runProcess 阻塞直到子进程退出。
  std::atomic<int> serverExit{-1};
  std::thread serverThread([&] {
    appfw::ProcessOptions opts;
    opts.executable = RPC_PROBE_PATH;
    opts.arguments = {"server", endpoint, readyFile.string()};
    auto res = appfw::runProcess(opts, 20000);
    serverExit = res.ok() ? res.value().exitCode : -99;
  });

  ASSERT_TRUE(waitForFile(readyFile)) << "server never wrote ready file";

  appfw::Error err;
  auto client = appfw::createRpcClient(endpoint, err);
  ASSERT_TRUE(client) << err.message;

  auto res = client->call("add", {{"a", 17}, {"b", 25}});
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_EQ(res.value()["sum"].get<int>(), 42);

  // 优雅收尾：调用 quit 让 server 主动停止并退出 0。
  auto quit = client->call("quit", nullptr);
  ASSERT_TRUE(quit.ok()) << quit.error().message;
  client->close();

  serverThread.join();
  EXPECT_EQ(serverExit.load(), 0) << "server should exit 0 after quit";

  fs::remove_all(tmp, ec);
}

#else  // !APPFW_HAS_NLOHMANN

TEST(RpcE2E, StubSkipped) {
  GTEST_SKIP() << "RPC disabled in stub build (no APPFW_HAS_NLOHMANN)";
}

#endif  // APPFW_HAS_NLOHMANN
