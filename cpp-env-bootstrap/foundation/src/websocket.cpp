#include <foundation/websocket.h>

#ifdef APPFW_HAS_IXWEBSOCKET
#include <ixwebsocket/ixConnectionState.h>
#include <ixwebsocket/ixNetSystem.h>
#include <ixwebsocket/ixWebSocketServer.h>
#endif

#include <mutex>
#include <unordered_map>
#include <utility>

namespace appfw {

namespace {

#ifdef APPFW_HAS_IXWEBSOCKET

// 基于 ixwebsocket 的实现。第三方符号只出现在本文件，产品只见 IWebSocketServer 接口。
class IxWebSocketServer final : public IWebSocketServer {
public:
  IxWebSocketServer() = default;
  ~IxWebSocketServer() override { close(); }

  bool listen(std::uint16_t port, MessageCallback onMessage, ConnectCallback onConnect,
              DisconnectCallback onDisconnect) override {
#ifdef _WIN32
    ix::initNetSystem(); // Windows 必须先 WSAStartup，否则 bind/listen 失败
#endif
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_) return false;
    onMessage_ = std::move(onMessage);
    onConnect_ = std::move(onConnect);
    onDisconnect_ = std::move(onDisconnect);

    auto server = std::make_unique<ix::WebSocketServer>(static_cast<int>(port), "127.0.0.1");
    server->setOnClientMessageCallback(
        [this](std::shared_ptr<ix::ConnectionState> state, ix::WebSocket& ws,
               const ix::WebSocketMessagePtr& msg) { onIxMessage(state, ws, msg); });

    auto result = server->listen();
    if (!result.first) return false;

    server_ = std::move(server);
    running_ = true;
    server_->start(); // 后台线程 accept/读写
    return true;
  }

  void send(std::uint64_t clientId, const std::string& message) override {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = byId_.find(clientId);
    if (it == byId_.end()) return;
    auto cit = clients_.find(it->second);
    if (cit == clients_.end() || cit->second.ws == nullptr) return;
    cit->second.ws->sendText(message);
  }

  void broadcast(const std::string& message) override {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& kv : clients_) {
      if (kv.second.ws) kv.second.ws->sendText(message);
    }
  }

  void close() override {
    std::unique_ptr<ix::WebSocketServer> server;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!running_ && !server_) return;
      running_ = false;
      server = std::move(server_);
      clients_.clear();
      byId_.clear();
    }
    if (server) server->stop(); // 锁外 join；Close 回调查到空表后安全返回
  }

  bool running() const override {
    std::lock_guard<std::mutex> lock(mutex_);
    return running_;
  }

private:
  struct Client {
    std::uint64_t id = 0;
    ix::WebSocket* ws = nullptr;
  };

  void onIxMessage(std::shared_ptr<ix::ConnectionState> state, ix::WebSocket& ws,
                   const ix::WebSocketMessagePtr& msg) {
    const std::string key = state->getId();
    using ix::WebSocketMessageType;
    if (msg->type == WebSocketMessageType::Open) {
      std::uint64_t id;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        id = nextId_++;
        clients_[key] = Client{id, &ws};
        byId_[id] = key;
      }
      if (onConnect_) onConnect_(id); // 用户回调在锁外，允许其内调 send/broadcast
    } else if (msg->type == WebSocketMessageType::Message) {
      std::uint64_t id;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = clients_.find(key);
        if (it == clients_.end()) return;
        id = it->second.id;
      }
      if (onMessage_) onMessage_(id, msg->str);
    } else if (msg->type == WebSocketMessageType::Close) {
      std::uint64_t id = 0;
      bool found = false;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = clients_.find(key);
        if (it != clients_.end()) {
          id = it->second.id;
          byId_.erase(id);
          clients_.erase(it);
          found = true;
        }
      }
      if (found && onDisconnect_) onDisconnect_(id);
    }
  }

  mutable std::mutex mutex_;
  bool running_ = false;
  std::unique_ptr<ix::WebSocketServer> server_;
  MessageCallback onMessage_;
  ConnectCallback onConnect_;
  DisconnectCallback onDisconnect_;
  std::unordered_map<std::string, Client> clients_; // key = connectionState->getId()
  std::unordered_map<std::uint64_t, std::string> byId_;
  std::uint64_t nextId_ = 1;
};

#else

// 桩：未启用底层 WebSocket 实现时的占位，listen 返回 false。
class StubWebSocketServer final : public IWebSocketServer {
public:
  bool listen(std::uint16_t, MessageCallback, ConnectCallback, DisconnectCallback) override {
    return false;
  }
  void send(std::uint64_t, const std::string&) override {}
  void broadcast(const std::string&) override {}
  void close() override {}
  bool running() const override { return false; }
};

#endif

} // namespace

std::unique_ptr<IWebSocketServer> createWebSocketServer() {
#ifdef APPFW_HAS_IXWEBSOCKET
  return std::make_unique<IxWebSocketServer>();
#else
  return std::make_unique<StubWebSocketServer>();
#endif
}

} // namespace appfw
