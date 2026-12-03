#include "rpc_framing.h"

#include <chrono>
#include <utility>

namespace appfw {
namespace internal {

#ifdef APPFW_HAS_NLOHMANN

// ===== framing helpers =====

std::string serializeFrame(const json& j) {
  return j.dump() + "\n";
}

json parseFrame(const std::string& line) {
  return json::parse(line, nullptr, false);
}

std::string makeRequestFrame(std::int64_t id, const std::string& method,
                             const json& params) {
  const json req = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
  return req.dump() + "\n";
}

std::string makeNotificationFrame(const std::string& method, const json& params) {
  const json n = {{"jsonrpc", "2.0"}, {"method", method}, {"params", params}};
  return n.dump() + "\n";
}

bool frameHasId(const json& j) {
  return j.is_object() && j.contains("id");
}

std::int64_t frameId(const json& j) {
  if (j.is_object() && j.contains("id") && j["id"].is_number_integer()) {
    return j["id"].get<std::int64_t>();
  }
  return -1;
}

bool frameIsError(const json& j) {
  return j.is_object() && j.contains("error") && j["error"].is_object();
}

std::string frameErrorMessage(const json& j) {
  if (frameIsError(j) && j["error"].contains("message") &&
      j["error"]["message"].is_string()) {
    return j["error"]["message"].get<std::string>();
  }
  return "rpc error";
}

json frameResult(const json& j) {
  if (j.is_object() && j.contains("result")) return j["result"];
  return json();
}

// ===== RpcClientCore =====

RpcClientCore::RpcClientCore(std::unique_ptr<IChannel> channel)
    : channel_(std::move(channel)) {
  if (channel_) {
    reader_ = std::thread([this] { readerLoop(); });
  }
}

RpcClientCore::~RpcClientCore() { close(); }

void RpcClientCore::setNotificationHandler(RpcNotificationHandler handler) {
  std::lock_guard<std::mutex> lock(mutex_);
  notif_handler_ = std::move(handler);
}

Result<json> RpcClientCore::call(const std::string& method, const json& params) {
  if (stop_.load()) return Error{"rpc client closed"};

  const std::int64_t id = next_id_++;
  auto pending = std::make_shared<Pending>();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_[id] = pending;
  }

  const std::string frame = makeRequestFrame(id, method, params);
  if (!channel_ || !channel_->writeAll(frame)) {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.erase(id);
    return Error{"rpc client: failed to write request"};
  }

  auto fut = pending->promise.get_future();
  constexpr auto kTimeout = std::chrono::seconds(5);
  if (fut.wait_for(kTimeout) == std::future_status::timeout) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = pending_.find(id);
    if (it == pending_.end()) {
      // 超时临界点 reader 已经取走并 set 值：直接取结果。
      return fut.get();
    }
    pending_.erase(it);
    return Error{"rpc call timeout: " + method};
  }
  return fut.get();
}

bool RpcClientCore::notify(const std::string& method, const json& params,
                           Error& error) {
  if (stop_.load()) {
    error.message = "rpc client closed";
    return false;
  }
  const std::string frame = makeNotificationFrame(method, params);
  if (!channel_ || !channel_->writeAll(frame)) {
    error.message = "rpc client: failed to write notification";
    return false;
  }
  return true;
}

void RpcClientCore::close() {
  if (stop_.exchange(true)) return;  // 幂等
  if (channel_) channel_->close();
  if (reader_.joinable()) reader_.join();
  failAllPending("rpc client closed");
}

void RpcClientCore::failAllPending(const std::string& reason) {
  std::map<std::int64_t, std::shared_ptr<Pending>> local;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    local.swap(pending_);
  }
  for (auto& kv : local) {
    try {
      kv.second->promise.set_value(Error{reason});
    } catch (...) {
      // promise 可能已被 set；忽略。
    }
  }
}

void RpcClientCore::readerLoop() {
  std::string line;
  while (!stop_.load() && channel_->readLine(line)) {
    json j = parseFrame(line);
    if (j.is_discarded()) continue;

    if (frameHasId(j)) {
      // 带 id = 响应帧：匹配挂起的 call()
      const std::int64_t id = frameId(j);
      std::shared_ptr<Pending> p;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = pending_.find(id);
        if (it != pending_.end()) {
          p = it->second;
          pending_.erase(it);
        }
      }
      if (p) {
        if (frameIsError(j)) {
          p->promise.set_value(Error{frameErrorMessage(j)});
        } else {
          p->promise.set_value(frameResult(j));
        }
      }
      // 找不到 = 超时已取走的过期响应，忽略。
      continue;
    }

    // 无 id = notification 帧：交给用户回调
    std::string method;
    json params = json::object();
    if (j.is_object() && j.contains("method") && j["method"].is_string()) {
      method = j["method"].get<std::string>();
      if (j.contains("params")) params = j["params"];
    }
    RpcNotificationHandler handler;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      handler = notif_handler_;
    }
    if (handler) {
      try {
        handler(method, params);
      } catch (...) {
        // 用户回调异常不得杀死读循环。
      }
    }
  }
  failAllPending("connection closed");
}

// ===== RpcServerCore =====

RpcServerCore::RpcServerCore(JsonRpcDispatcher& dispatcher,
                             std::unique_ptr<IListener> listener)
    : dispatcher_(&dispatcher), listener_(std::move(listener)) {}

RpcServerCore::~RpcServerCore() { stop(); }

bool RpcServerCore::start(Error& /*error*/) {
  if (running_.exchange(true)) return true;  // 已启动
  accept_thread_ = std::thread([this] { acceptLoop(); });
  return true;
}

void RpcServerCore::stop() {
  if (!running_.exchange(false)) return;
  if (listener_) listener_->stop();
  if (accept_thread_.joinable()) accept_thread_.join();

  // 关闭所有连接以唤醒阻塞中的读循环，再回收线程。
  std::vector<std::shared_ptr<Connection>> snapshot;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot = connections_;
  }
  for (auto& conn : snapshot) {
    if (conn->channel) conn->channel->close();
  }
  for (auto& conn : snapshot) {
    if (conn->thread.joinable()) conn->thread.join();
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    connections_.clear();
  }
}

void RpcServerCore::broadcastNotification(const std::string& method,
                                          const json& params) {
  const std::string frame = makeNotificationFrame(method, params);
  std::vector<std::shared_ptr<Connection>> snapshot;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot = connections_;
  }
  for (auto& conn : snapshot) {
    if (conn->done.load()) continue;
    std::lock_guard<std::mutex> wlock(conn->write_mutex);
    if (conn->channel) conn->channel->writeAll(frame);
  }
}

void RpcServerCore::acceptLoop() {
  while (running_.load()) {
    std::unique_ptr<IChannel> ch;
    if (!listener_->accept(ch)) break;
    auto conn = std::make_shared<Connection>();
    conn->channel = std::move(ch);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      connections_.push_back(conn);
    }
    conn->thread = std::thread([this, conn] { connectionLoop(conn); });
    reap();
  }
}

void RpcServerCore::connectionLoop(std::shared_ptr<Connection> conn) {
  std::string line;
  while (conn->channel && conn->channel->readLine(line)) {
    const std::string resp = dispatcher_->handle(line);
    if (!resp.empty()) {
      std::string frame = resp;
      frame.push_back('\n');
      std::lock_guard<std::mutex> wlock(conn->write_mutex);
      if (conn->channel) conn->channel->writeAll(frame);
    }
  }
  conn->done.store(true);
}

void RpcServerCore::reap() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::shared_ptr<Connection>> alive;
  alive.reserve(connections_.size());
  for (auto& conn : connections_) {
    if (conn->done.load() && conn->thread.joinable()) {
      conn->thread.join();
    } else {
      alive.push_back(conn);
    }
  }
  connections_.swap(alive);
}

#else  // !APPFW_HAS_NLOHMANN —— 桩：无 nlohmann 时传输不可用，但保证可编译。

std::string serializeFrame(const json&) { return {}; }
json parseFrame(const std::string&) { return json{}; }
std::string makeRequestFrame(std::int64_t, const std::string&, const json&) {
  return {};
}
std::string makeNotificationFrame(const std::string&, const json&) { return {}; }
bool frameHasId(const json&) { return false; }
std::int64_t frameId(const json&) { return -1; }
bool frameIsError(const json&) { return false; }
std::string frameErrorMessage(const json&) { return {}; }
json frameResult(const json&) { return json{}; }

RpcClientCore::RpcClientCore(std::unique_ptr<IChannel>) {}
RpcClientCore::~RpcClientCore() = default;
void RpcClientCore::setNotificationHandler(RpcNotificationHandler) {}
Result<json> RpcClientCore::call(const std::string&, const json&) {
  return Error{"RPC unavailable: JSON support disabled"};
}
bool RpcClientCore::notify(const std::string&, const json&, Error& error) {
  error.message = "RPC unavailable: JSON support disabled";
  return false;
}
void RpcClientCore::close() {}
void RpcClientCore::readerLoop() {}
void RpcClientCore::failAllPending(const std::string&) {}

RpcServerCore::RpcServerCore(JsonRpcDispatcher&, std::unique_ptr<IListener>) {}
RpcServerCore::~RpcServerCore() = default;
bool RpcServerCore::start(Error&) { return false; }
void RpcServerCore::stop() {}
void RpcServerCore::broadcastNotification(const std::string&, const json&) {}
void RpcServerCore::acceptLoop() {}
void RpcServerCore::connectionLoop(std::shared_ptr<Connection>) {}
void RpcServerCore::reap() {}

#endif  // APPFW_HAS_NLOHMANN

} // namespace internal
} // namespace appfw
