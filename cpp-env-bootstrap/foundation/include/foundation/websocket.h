#pragma once

#include <foundation/foundation_api.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace appfw {

// WebSocket 服务端接口。第三方实现封装在本接口后，产品只依赖此接口，
// 不出现任何第三方符号/头。默认绑定 127.0.0.1，仅 ws://（无 TLS），
// 面向本机"引擎 ↔ UI"通道。clientId 由实现分配，用于定向 send。
class IWebSocketServer {
public:
  using ConnectCallback = std::function<void(std::uint64_t clientId)>;
  using MessageCallback = std::function<void(std::uint64_t clientId, const std::string& message)>;
  using DisconnectCallback = std::function<void(std::uint64_t clientId)>;

  virtual ~IWebSocketServer() = default;

  // 开始监听（非阻塞，后台线程处理连接）。成功返回 true。
  virtual bool listen(std::uint16_t port,
                      MessageCallback onMessage,
                      ConnectCallback onConnect = nullptr,
                      DisconnectCallback onDisconnect = nullptr) = 0;

  virtual void send(std::uint64_t clientId, const std::string& message) = 0;
  virtual void broadcast(const std::string& message) = 0;

  // 停止监听并断开所有连接；幂等。
  virtual void close() = 0;
  virtual bool running() const = 0;
};

// 工厂：返回 WebSocket 服务端实现。
// 未启用底层实现时返回"未实现"桩（listen 返回 false，running 恒 false）。
APPFW_API std::unique_ptr<IWebSocketServer> createWebSocketServer();

} // namespace appfw
