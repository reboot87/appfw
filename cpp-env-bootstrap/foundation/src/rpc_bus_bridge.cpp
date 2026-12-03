#include <foundation/rpc_bus_bridge.h>

#include <foundation/event_bus.h>
#include <foundation/json_rpc.h>
#include <foundation/rpc_transport.h>

#include <atomic>
#include <memory>
#include <string>

namespace appfw {

struct RpcBusBridge::Impl {
  EventBus& bus;
  IRpcServer& server;
  // 存活标志：dispatcher 没有 unregisterMethod，bridge 析构后仍持有
  // 指向 bridge 捕获体的 std::function。用 shared flag 让旧回调安全 no-op，
  // 避免触碰已销毁的 bus/server。
  std::shared_ptr<std::atomic<bool>> alive;
  EventBus::SubscriptionId wildcard_id = 0;

  Impl(EventBus& b, IRpcServer& s)
      : bus(b), server(s),
        alive(std::make_shared<std::atomic<bool>>(true)) {}
};

RpcBusBridge::RpcBusBridge(EventBus& bus, IRpcServer& server,
                           JsonRpcDispatcher& dispatcher)
    : impl_(std::make_unique<Impl>(bus, server)) {
  (void)dispatcher;  // 桩分支（无 nlohmann）不注册方法
#ifdef APPFW_HAS_NLOHMANN
  auto alive = impl_->alive;
  EventBus* busPtr = &bus;
  IRpcServer* serverPtr = &server;

  // remote -> local：对端 RPC "bus.publish" → 本地 EventBus.publish
  dispatcher.registerMethod("bus.publish",
                            [alive, busPtr](const json& params) -> json {
                              if (!alive->load()) return json();
                              std::string topic;
                              std::string payload;
                              if (params.is_object()) {
                                if (params.contains("topic") &&
                                    params["topic"].is_string()) {
                                  topic = params["topic"].get<std::string>();
                                }
                                if (params.contains("payload") &&
                                    params["payload"].is_string()) {
                                  payload = params["payload"].get<std::string>();
                                }
                              }
                              busPtr->publish(topic, payload);
                              return json();
                            });

  // local -> remote：本地任意 publish → 广播 bus.event 给所有连接
  impl_->wildcard_id = bus.subscribeAll(
      [alive, serverPtr](const std::string& topic, const std::string& payload) {
        if (!alive->load()) return;
        serverPtr->broadcastNotification(
            "bus.event", {{"topic", topic}, {"payload", payload}});
      });
#endif
}

RpcBusBridge::~RpcBusBridge() {
  if (!impl_) return;
#ifdef APPFW_HAS_NLOHMANN
  impl_->alive->store(false);
  impl_->bus.flush();  // 等在途派发完成，确保退订后无回调再触碰 server
  impl_->bus.unsubscribe("*", impl_->wildcard_id);
#endif
}

} // namespace appfw
