#pragma once

// 内部头（foundation/src/，不被 check-layers 规则 2 扫描）：
// 跨进程 RPC 传输的平台无关核心。
//
// 分层：
//   IChannel  / IListener —— 平台相关（命名管道 / Unix 套接字），由
//                            rpc_transport_win.cpp / _posix.cpp 实现。
//   RpcClientCore / RpcServerCore —— 平台无关，复用 JsonRpcDispatcher。
//   framing helpers —— NDJSON 序列化/解析。
//
// 公共 API（IRpcClient/IRpcServer/rpcEndpoint/工厂）见
// foundation/include/foundation/rpc_transport.h。

#include <foundation/json.h>
#include <foundation/json_rpc.h>
#include <foundation/rpc_transport.h>

#include <atomic>
#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace appfw {
namespace internal {

// 一条双工字节流连接的抽象：按行读、整块写。
// 实现由平台提供（Windows 命名管道 / POSIX Unix 套接字）。
class IChannel {
public:
  virtual ~IChannel() = default;
  // 读一整行（不含末尾 '\n'；兼容 '\r\n' 会去掉 '\r'）。
  // 返回 false 表示连接关闭或出错（调用方应结束读循环）。
  virtual bool readLine(std::string& out) = 0;
  // 把 data 全部写出（内部循环写满）。返回 false 表示出错。
  virtual bool writeAll(const std::string& data) = 0;
  // 关闭连接，唤醒阻塞中的 readLine。幂等。
  virtual void close() = 0;
};

// 监听器抽象：阻塞 accept 新连接，直到 stop()。
class IListener {
public:
  virtual ~IListener() = default;
  // 阻塞等待一个新连接；成功写入 outChannel 返回 true。
  // stop() 被调用后返回 false。
  virtual bool accept(std::unique_ptr<IChannel>& outChannel) = 0;
  // 唤醒阻塞中的 accept 并停止监听。幂等。
  virtual void stop() = 0;
};

// ===== NDJSON framing helpers =====
// 所有 json 操作仅在 APPFW_HAS_NLOHMANN 下真实生效；否则退化为桩。
std::string serializeFrame(const json& j);                  // j.dump() + '\n'
json parseFrame(const std::string& line);                   // 非抛异常解析
std::string makeRequestFrame(std::int64_t id, const std::string& method,
                             const json& params);           // 带 id 的请求帧
std::string makeNotificationFrame(const std::string& method,
                                  const json& params);       // 无 id 的通知帧
bool frameHasId(const json& j);
std::int64_t frameId(const json& j);                        // 非整型返回 -1
bool frameIsError(const json& j);
std::string frameErrorMessage(const json& j);
json frameResult(const json& j);

// 全双工客户端：后台 reader 路由响应（带 id）与通知（无 id）。
class RpcClientCore : public IRpcClient {
public:
  explicit RpcClientCore(std::unique_ptr<IChannel> channel);
  ~RpcClientCore() override;

  void setNotificationHandler(RpcNotificationHandler handler) override;
  Result<json> call(const std::string& method, const json& params) override;
  bool notify(const std::string& method, const json& params, Error& error) override;
  void close() override;

private:
  void readerLoop();
  void failAllPending(const std::string& reason);

  struct Pending {
    std::promise<Result<json>> promise;
  };

  std::unique_ptr<IChannel> channel_;
  std::atomic<bool> stop_{false};
  std::thread reader_;
  std::mutex mutex_;
  std::map<std::int64_t, std::shared_ptr<Pending>> pending_;
  std::atomic<std::int64_t> next_id_{1};
  RpcNotificationHandler notif_handler_;
};

// 服务端：accept 循环 + 每连接分发 + 广播。
class RpcServerCore : public IRpcServer {
public:
  RpcServerCore(JsonRpcDispatcher& dispatcher, std::unique_ptr<IListener> listener);
  ~RpcServerCore() override;

  bool start(Error& error) override;
  void stop() override;
  void broadcastNotification(const std::string& method, const json& params) override;

private:
  struct Connection {
    std::unique_ptr<IChannel> channel;
    std::thread thread;
    std::mutex write_mutex;
    std::atomic<bool> done{false};
  };

  void acceptLoop();
  void connectionLoop(std::shared_ptr<Connection> conn);
  void reap();  // 回收已结束的连接线程

  JsonRpcDispatcher* dispatcher_;
  std::unique_ptr<IListener> listener_;
  std::atomic<bool> running_{false};
  std::thread accept_thread_;
  std::mutex mutex_;
  std::vector<std::shared_ptr<Connection>> connections_;
};

} // namespace internal
} // namespace appfw
