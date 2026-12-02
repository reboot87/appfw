#pragma once

#include <foundation/foundation_api.h>
#include <foundation/json.h>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>

namespace appfw {

// JSON-RPC 2.0 标准错误码。
namespace rpc {
inline constexpr int kParseError = -32700;
inline constexpr int kInvalidRequest = -32600;
inline constexpr int kMethodNotFound = -32601;
inline constexpr int kInvalidParams = -32602;
inline constexpr int kInternalError = -32603;
} // namespace rpc

// handler 抛出此异常以返回自定义 JSON-RPC 错误码/数据；其他 std::exception 归为 internal error。
class RpcException : public std::runtime_error {
public:
  RpcException(int code, const std::string& message, json data = json())
      : std::runtime_error(message), code(code), data(std::move(data)) {}
  int code;
  json data;
};

// 传输无关的 JSON-RPC 2.0 分发器：只负责请求/响应/通知/批量与错误码，
// 不绑定 WebSocket/stdio/HTTP 等任何传输。产品注册 method，引擎按 method 路由。
class APPFW_API JsonRpcDispatcher {
public:
  using Handler = std::function<json(const json& params)>;

  JsonRpcDispatcher();
  ~JsonRpcDispatcher();
  JsonRpcDispatcher(const JsonRpcDispatcher&) = delete;
  JsonRpcDispatcher& operator=(const JsonRpcDispatcher&) = delete;

  void registerMethod(const std::string& name, Handler handler);
  bool hasMethod(const std::string& name) const;

  // 处理一段 JSON-RPC 报文文本，返回响应文本；纯 notification（无需响应）返回空串。
  std::string handle(const std::string& requestText);

  // 处理已解析请求，返回响应 json；notification 返回 null json。
  json handleMessage(const json& request);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace appfw
