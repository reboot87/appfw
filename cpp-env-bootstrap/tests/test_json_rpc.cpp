#include <foundation/json_rpc.h>
#include <gtest/gtest.h>

#include <string>

#ifdef APPFW_HAS_NLOHMANN

using appfw::json;

TEST(JsonRpc, PingPong) {
  appfw::JsonRpcDispatcher d;
  d.registerMethod("ping", [](const json&) { return json("pong"); });
  auto j = json::parse(d.handle(R"({"jsonrpc":"2.0","id":1,"method":"ping"})"));
  EXPECT_EQ(j["result"], "pong");
  EXPECT_EQ(j["id"], 1);
  EXPECT_EQ(j["jsonrpc"], "2.0");
}

TEST(JsonRpc, ParamsPassed) {
  appfw::JsonRpcDispatcher d;
  d.registerMethod("add", [](const json& p) {
    return json(p["a"].get<int>() + p["b"].get<int>());
  });
  auto j = json::parse(
      d.handle(R"({"jsonrpc":"2.0","id":2,"method":"add","params":{"a":2,"b":3}})"));
  EXPECT_EQ(j["result"], 5);
}

TEST(JsonRpc, NotificationReturnsEmpty) {
  appfw::JsonRpcDispatcher d;
  d.registerMethod("ping", [](const json&) { return json("pong"); });
  EXPECT_EQ(d.handle(R"({"jsonrpc":"2.0","method":"ping"})"), "");
}

TEST(JsonRpc, MethodNotFound) {
  appfw::JsonRpcDispatcher d;
  auto j = json::parse(d.handle(R"({"jsonrpc":"2.0","id":1,"method":"nope"})"));
  EXPECT_EQ(j["error"]["code"], -32601);
}

TEST(JsonRpc, ParseError) {
  appfw::JsonRpcDispatcher d;
  auto j = json::parse(d.handle("{bad json"));
  EXPECT_EQ(j["error"]["code"], -32700);
}

TEST(JsonRpc, BatchCountsOnlyNonNotifications) {
  appfw::JsonRpcDispatcher d;
  d.registerMethod("ping", [](const json&) { return json("pong"); });
  auto j = json::parse(d.handle(
      R"([{"jsonrpc":"2.0","id":1,"method":"ping"},{"jsonrpc":"2.0","method":"ping"}])"));
  ASSERT_TRUE(j.is_array());
  EXPECT_EQ(j.size(), 1u); // 一个 request + 一个 notification，仅 1 个响应
}

TEST(JsonRpc, CustomErrorCodeViaException) {
  appfw::JsonRpcDispatcher d;
  d.registerMethod("fail", [](const json&) -> json {
    throw appfw::RpcException(appfw::rpc::kInvalidParams, "bad params");
  });
  auto j = json::parse(d.handle(R"({"jsonrpc":"2.0","id":5,"method":"fail"})"));
  EXPECT_EQ(j["error"]["code"], -32602);
  EXPECT_EQ(j["error"]["message"], "bad params");
}

#else

TEST(JsonRpc, StubDisabledReturnsEmpty) {
  appfw::JsonRpcDispatcher d;
  EXPECT_EQ(d.handle("anything"), "");
}

#endif
