#pragma once

// 进程间消息总线桥接：把本地 EventBus 与对端 RPC 连接互通。
//
//   remote -> local：对端调用 RPC 方法 "bus.publish"{"topic","payload"}
//                    → 本地 EventBus.publish(topic, payload)
//   local  -> remote：本地任意 publish（通过 EventBus::subscribeAll 通配捕获）
//                    → 向所有 RPC 连接广播 notification "bus.event"
//
// 本头零平台依赖、零第三方符号。
#include <foundation/foundation_api.h>
#include <memory>

namespace appfw {

class EventBus;
class IRpcServer;
class JsonRpcDispatcher;

class APPFW_API RpcBusBridge {
public:
  // 构造时在 dispatcher 上注册 "bus.publish"，并订阅 EventBus 通配。
  // bus / server / dispatcher 必须比 bridge 活得久。
  RpcBusBridge(EventBus& bus, IRpcServer& server, JsonRpcDispatcher& dispatcher);
  ~RpcBusBridge();

  RpcBusBridge(const RpcBusBridge&) = delete;
  RpcBusBridge& operator=(const RpcBusBridge&) = delete;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace appfw
