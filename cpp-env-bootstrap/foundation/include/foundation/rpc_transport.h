#pragma once

// 跨进程 JSON-RPC 传输：Windows 命名管道 / POSIX Unix 域套接字，
// 复用 foundation/json_rpc.h 的 JsonRpcDispatcher（传输无关）。
//
// 帧格式：NDJSON —— 每行一条 JSON-RPC 报文，以 '\n' 结尾。
// JsonRpcDispatcher::handle() 返回 compact dump（单行无换行），天然适配。
//
// 本头是公共接口：零平台头、零第三方符号（仅依赖 appfw::json / Result）。
// 平台实现（windows.h / sys/socket.h）封装在 foundation/src 内部。

#include <foundation/foundation_api.h>
#include <foundation/json.h>
#include <foundation/result.h>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace appfw {

class JsonRpcDispatcher;

// 客户端收到服务端推送的 notification（无 id 的帧）时回调。
using RpcNotificationHandler =
    std::function<void(const std::string& method, const json& params)>;

// 全双工 RPC 客户端：后台线程读帧；带 id 的帧匹配挂起的 call()，
// 无 id 的帧交给 setNotificationHandler 回调。
class IRpcClient {
public:
  virtual ~IRpcClient() = default;

  // 设置 notification（服务端主动推送）处理器。线程安全。
  virtual void setNotificationHandler(RpcNotificationHandler handler) = 0;

  // 发起一个 JSON-RPC 请求并阻塞等待响应。成功返回 result；
  // 对端返回 error 帧、超时或连接断开时返回 Error。
  virtual Result<json> call(const std::string& method, const json& params) = 0;

  // 发送一个 notification（无 id，不期待响应）。成功返回 true。
  virtual bool notify(const std::string& method, const json& params, Error& error) = 0;

  // 关闭连接并停止后台读线程；幂等。析构自动调用。
  virtual void close() = 0;
};

// RPC 服务端：接受连接，每连接一个读循环把帧交给 dispatcher，
// 并能向所有连接广播 notification。
class IRpcServer {
public:
  virtual ~IRpcServer() = default;

  // 开始监听（非阻塞，后台线程 accept）。成功返回 true。
  virtual bool start(Error& error) = 0;

  // 停止监听、断开所有连接并回收线程；幂等。析构自动调用。
  virtual void stop() = 0;

  // 向所有当前连接广播一条 notification（无 id 帧）。
  virtual void broadcastNotification(const std::string& method, const json& params) = 0;
};

// 把逻辑名解析为传输地址：
//   Windows -> \\.\pipe\<name>
//   POSIX   -> <tmp>/appfw-<name>.sock
// 仅做字符串变换，不创建任何资源。
APPFW_API std::string rpcEndpoint(std::string_view name);

// 工厂：创建服务端，绑定到 endpoint，使用 dispatcher 处理请求。
// 未启用 JSON（无 APPFW_HAS_NLOHMANN）时返回 nullptr 并填充 error。
APPFW_API std::unique_ptr<IRpcServer> createRpcServer(JsonRpcDispatcher& dispatcher,
                                                      const std::string& endpoint,
                                                      Error& error);

// 工厂：连接到 endpoint 的客户端。失败返回 nullptr 并填充 error。
APPFW_API std::unique_ptr<IRpcClient> createRpcClient(const std::string& endpoint,
                                                      Error& error);

} // namespace appfw
