// 进程间消息总线桥接测试：验证 remote<->local 双向事件转发。
#include <foundation/rpc_bus_bridge.h>
#include <foundation/rpc_transport.h>
#include <foundation/json_rpc.h>
#include <foundation/event_bus.h>
#include <foundation/id.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

#ifdef APPFW_HAS_NLOHMANN

namespace {

std::string uniqueEndpoint() {
  return appfw::rpcEndpoint("bus-test-" + appfw::newUuid());
}

template <typename Pred>
bool waitUntil(Pred&& pred, std::chrono::milliseconds timeout = 3000ms) {
  const auto end = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < end) {
    if (pred()) return true;
    std::this_thread::sleep_for(5ms);
  }
  return pred();
}

}  // namespace

// remote -> local：客户端调用 bus.publish → 本地 EventBus 订阅者收到
TEST(RpcBusBridge, RemotePublishDeliversToLocalSubscriber) {
  appfw::JsonRpcDispatcher disp;
  appfw::EventBus bus;
  const std::string ep = uniqueEndpoint();
  appfw::Error err;
  auto server = appfw::createRpcServer(disp, ep, err);
  ASSERT_TRUE(server) << err.message;
  ASSERT_TRUE(server->start(err)) << err.message;

  appfw::RpcBusBridge bridge(bus, *server, disp);

  std::atomic<int> got{0};
  std::string received_payload;
  bus.subscribe("chat", [&](const std::string& payload) {
    received_payload = payload;
    got++;
  });

  auto client = appfw::createRpcClient(ep, err);
  ASSERT_TRUE(client) << err.message;

  auto res = client->call("bus.publish",
                          {{"topic", "chat"}, {"payload", "hello"}});
  ASSERT_TRUE(res.ok()) << res.error().message;

  EXPECT_TRUE(waitUntil([&] { return got.load() == 1; }));
  bus.flush();
  EXPECT_EQ(received_payload, "hello");
}

// local -> remote：本地 publish → 所有客户端收到 bus.event notification
TEST(RpcBusBridge, LocalPublishBroadcastsToClients) {
  appfw::JsonRpcDispatcher disp;
  appfw::EventBus bus;
  const std::string ep = uniqueEndpoint();
  appfw::Error err;
  auto server = appfw::createRpcServer(disp, ep, err);
  ASSERT_TRUE(server->start(err));

  appfw::RpcBusBridge bridge(bus, *server, disp);

  std::atomic<int> got{0};
  std::string got_topic;
  std::string got_payload;
  auto client = appfw::createRpcClient(ep, err);
  ASSERT_TRUE(client);
  client->setNotificationHandler(
      [&](const std::string& method, const appfw::json& params) {
        if (method == "bus.event") {
          got_topic = params["topic"].get<std::string>();
          got_payload = params["payload"].get<std::string>();
          got++;
        }
      });

  bus.publish("news", "breaking");
  bus.flush();

  EXPECT_TRUE(waitUntil([&] { return got.load() == 1; }));
  EXPECT_EQ(got_topic, "news");
  EXPECT_EQ(got_payload, "breaking");
}

// 多个客户端都应收到本地 publish 的广播
TEST(RpcBusBridge, LocalPublishReachesMultipleClients) {
  appfw::JsonRpcDispatcher disp;
  appfw::EventBus bus;
  const std::string ep = uniqueEndpoint();
  appfw::Error err;
  auto server = appfw::createRpcServer(disp, ep, err);
  ASSERT_TRUE(server->start(err));

  appfw::RpcBusBridge bridge(bus, *server, disp);

  constexpr int kClients = 3;
  std::atomic<int> received{0};
  std::vector<std::unique_ptr<appfw::IRpcClient>> clients;
  for (int i = 0; i < kClients; ++i) {
    auto c = appfw::createRpcClient(ep, err);
    ASSERT_TRUE(c) << err.message;
    c->setNotificationHandler(
        [&](const std::string& method, const appfw::json&) {
          if (method == "bus.event") received++;
        });
    clients.push_back(std::move(c));
  }

  bus.publish("multi", "blast");
  bus.flush();

  EXPECT_TRUE(waitUntil([&] { return received.load() == kClients; }));
}

// 普通 RPC 方法在桥接存在时仍正常工作（不干扰 bus.publish）
TEST(RpcBusBridge, RegularRpcStillWorksAlongsideBridge) {
  appfw::JsonRpcDispatcher disp;
  disp.registerMethod("echo", [](const appfw::json& p) { return p; });
  appfw::EventBus bus;
  const std::string ep = uniqueEndpoint();
  appfw::Error err;
  auto server = appfw::createRpcServer(disp, ep, err);
  ASSERT_TRUE(server->start(err));
  appfw::RpcBusBridge bridge(bus, *server, disp);

  auto client = appfw::createRpcClient(ep, err);
  ASSERT_TRUE(client);

  auto res = client->call("echo", {{"ok", true}});
  ASSERT_TRUE(res.ok()) << res.error().message;
  EXPECT_TRUE(res.value()["ok"].get<bool>());
}

#else  // !APPFW_HAS_NLOHMANN —— 桩构建：桥接可构造但不注册/转发

TEST(RpcBusBridge, StubConstructsWithoutCrash) {
  appfw::JsonRpcDispatcher disp;
  appfw::EventBus bus;
  const std::string ep = appfw::rpcEndpoint("bus-stub");
  appfw::Error err;
  auto server = appfw::createRpcServer(disp, ep, err);
  // 桩构建下 server 为 nullptr；此处仅验证桥接头文件可编译，不依赖 server。
  if (server) {
    appfw::RpcBusBridge bridge(bus, *server, disp);
  }
  SUCCEED();
}

#endif  // APPFW_HAS_NLOHMANN
