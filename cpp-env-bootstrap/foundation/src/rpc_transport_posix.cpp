// 跨进程 RPC 传输：POSIX Unix 域套接字实现。
// 整个文件仅在 !_WIN32 下编译（Windows 见 rpc_transport_win.cpp）。
// 平台头（sys/socket.h 等）只出现在这里——公共头零平台依赖。
#ifndef _WIN32

#include "rpc_framing.h"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <poll.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace appfw {
namespace {

void closeFd(int& fd) {
  if (fd >= 0) {
    ::close(fd);
    fd = -1;
  }
}

// 单条 Unix 套接字连接的 IChannel。读用 poll + 超时轮询 closed_。
class PosixChannel : public internal::IChannel {
public:
  explicit PosixChannel(int fd) : fd_(fd) {}

  ~PosixChannel() override { close(); }

  bool readLine(std::string& out) override {
    while (!closed_.load()) {
      const auto pos = buffer_.find('\n');
      if (pos != std::string::npos) {
        out = buffer_.substr(0, pos);
        buffer_.erase(0, pos + 1);
        if (!out.empty() && out.back() == '\r') out.pop_back();
        return true;
      }

      struct pollfd pfd {};
      pfd.fd = fd_;
      pfd.events = POLLIN;
      const int r = ::poll(&pfd, 1, 100);
      if (r < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      if (r == 0) continue;  // 超时，重新检查 closed_
      if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return false;

      char chunk[8192];
      const ssize_t n = ::read(fd_, chunk, sizeof(chunk));
      if (n > 0) {
        buffer_.append(chunk, static_cast<std::size_t>(n));
        continue;
      }
      if (n == 0) return false;  // 对端关闭
      if (errno == EINTR) continue;
      return false;
    }
    return false;
  }

  bool writeAll(const std::string& data) override {
    if (closed_.load()) return false;
    std::lock_guard<std::mutex> lock(write_mutex_);
    const char* p = data.data();
    std::size_t remaining = data.size();
    while (remaining > 0) {
      const ssize_t n = ::write(fd_, p, remaining);
      if (n > 0) {
        p += static_cast<std::size_t>(n);
        remaining -= static_cast<std::size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) continue;
      return false;
    }
    return true;
  }

  void close() override {
    if (closed_.exchange(true)) return;
    if (fd_ >= 0) {
      ::shutdown(fd_, SHUT_RDWR);  // 唤醒阻塞中的 poll/read
    }
  }

private:
  int fd_;
  std::string buffer_;
  std::mutex write_mutex_;
  std::atomic<bool> closed_{false};
};

// Unix 套接字监听器：poll 监听 fd + 超时轮询 stopped_。
class PosixListener : public internal::IListener {
public:
  explicit PosixListener(const std::string& path) {
    listen_fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (listen_fd_ < 0) return;

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    ::unlink(addr.sun_path);  // 清理残留

    if (::bind(listen_fd_, reinterpret_cast<struct sockaddr*>(&addr),
               sizeof(addr)) < 0) {
      closeFd(listen_fd_);
      return;
    }
    if (::listen(listen_fd_, 16) < 0) {
      closeFd(listen_fd_);
      return;
    }
  }

  ~PosixListener() override {
    stop();
    closeFd(listen_fd_);
  }

  bool accept(std::unique_ptr<internal::IChannel>& out) override {
    if (listen_fd_ < 0) return false;
    while (!stopped_.load()) {
      struct pollfd pfd {};
      pfd.fd = listen_fd_;
      pfd.events = POLLIN;
      const int r = ::poll(&pfd, 1, 100);
      if (r < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      if (r == 0) continue;
      if (pfd.revents & (POLLERR | POLLNVAL)) return false;

      const int cfd = ::accept(listen_fd_, nullptr, nullptr);
      if (cfd < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      out = std::make_unique<PosixChannel>(cfd);
      return true;
    }
    return false;
  }

  void stop() override { stopped_.store(true); }

private:
  int listen_fd_ = -1;
  std::atomic<bool> stopped_{false};
};

} // namespace

std::string rpcEndpoint(std::string_view name) {
  const std::filesystem::path dir = std::filesystem::temp_directory_path();
  return (dir / ("appfw-" + std::string(name) + ".sock")).string();
}

std::unique_ptr<IRpcServer> createRpcServer(JsonRpcDispatcher& dispatcher,
                                            const std::string& endpoint,
                                            Error& error) {
  (void)dispatcher;  // 桩分支（无 nlohmann）不使用
  (void)endpoint;
  (void)error;
#ifdef APPFW_HAS_NLOHMANN
  auto listener = std::make_unique<PosixListener>(endpoint);
  return std::make_unique<internal::RpcServerCore>(dispatcher, std::move(listener));
#else
  error.message = "RPC transport requires nlohmann JSON (APPFW_USE_NLOHMANN=OFF)";
  return nullptr;
#endif
}

std::unique_ptr<IRpcClient> createRpcClient(const std::string& endpoint,
                                            Error& error) {
  (void)endpoint;  // 桩分支（无 nlohmann）不使用
  (void)error;
#ifdef APPFW_HAS_NLOHMANN
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) {
    error.message = std::string("failed to create socket: ") + std::strerror(errno);
    return nullptr;
  }
  struct sockaddr_un addr {};
  addr.sun_family = AF_UNIX;
  std::strncpy(addr.sun_path, endpoint.c_str(), sizeof(addr.sun_path) - 1);
  if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
    error.message =
        "failed to connect to rpc endpoint '" + endpoint + "': " + std::strerror(errno);
    ::close(fd);
    return nullptr;
  }
  return std::make_unique<internal::RpcClientCore>(std::make_unique<PosixChannel>(fd));
#else
  error.message = "RPC transport requires nlohmann JSON (APPFW_USE_NLOHMANN=OFF)";
  return nullptr;
#endif
}

} // namespace appfw

#endif // !_WIN32
