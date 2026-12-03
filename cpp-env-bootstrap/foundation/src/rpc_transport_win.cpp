// 跨进程 RPC 传输：Windows 命名管道实现。
// 整个文件仅在 _WIN32 下编译（POSIX 见 rpc_transport_posix.cpp）。
// <windows.h> 只出现在这里——公共头 rpc_transport.h 零平台依赖。
#ifdef _WIN32

#include "rpc_framing.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace appfw {
namespace {

std::wstring utf8ToWide(const std::string& text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring wide(static_cast<std::size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                      wide.data(), length);
  return wide;
}

// 单条命名管道连接的 IChannel。读用 overlapped + 事件，可被 close() 唤醒。
class WinChannel : public internal::IChannel {
public:
  explicit WinChannel(HANDLE pipe) : pipe_(pipe) {
    read_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    closed_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ZeroMemory(&ov_, sizeof(ov_));
    ov_.hEvent = read_event_;
  }

  ~WinChannel() override {
    close();
    if (read_event_) CloseHandle(read_event_);
    if (closed_event_) CloseHandle(closed_event_);
    if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
  }

  bool readLine(std::string& out) override {
    while (!closed_.load()) {
      // 先看缓冲里是否已有完整行（一次读可能带回多条帧）
      const auto pos = buffer_.find('\n');
      if (pos != std::string::npos) {
        out = buffer_.substr(0, pos);
        buffer_.erase(0, pos + 1);
        if (!out.empty() && out.back() == '\r') out.pop_back();
        return true;
      }

      ResetEvent(read_event_);
      DWORD read = 0;
      const BOOL ok = ReadFile(pipe_, read_buf_, sizeof(read_buf_), &read, &ov_);
      if (!ok) {
        const DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) return false;
        HANDLE handles[2] = {read_event_, closed_event_};
        const DWORD w = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (w == WAIT_OBJECT_0 + 1) {  // 被 close 唤醒
          CancelIoEx(pipe_, &ov_);
          DWORD got = 0;
          GetOverlappedResult(pipe_, &ov_, &got, TRUE);  // 等取消完成
          return false;
        }
        if (w != WAIT_OBJECT_0) return false;
        if (!GetOverlappedResult(pipe_, &ov_, &read, FALSE)) return false;
      }
      if (read == 0) return false;  // 对端关闭
      buffer_.append(read_buf_, read);
    }
    return false;
  }

  bool writeAll(const std::string& data) override {
    if (closed_.load()) return false;
    std::lock_guard<std::mutex> lock(write_mutex_);
    const char* p = data.data();
    std::size_t remaining = data.size();
    while (remaining > 0) {
      DWORD wrote = 0;
      if (!WriteFile(pipe_, p, static_cast<DWORD>(remaining), &wrote, nullptr) ||
          wrote == 0) {
        return false;
      }
      p += wrote;
      remaining -= static_cast<std::size_t>(wrote);
    }
    return true;
  }

  void close() override {
    if (closed_.exchange(true)) return;
    SetEvent(closed_event_);
    if (pipe_ != INVALID_HANDLE_VALUE) {
      CancelIoEx(pipe_, nullptr);
      FlushFileBuffers(pipe_);  // best-effort
    }
  }

private:
  HANDLE pipe_;
  HANDLE read_event_ = nullptr;
  HANDLE closed_event_ = nullptr;
  OVERLAPPED ov_{};
  char read_buf_[8192];
  std::string buffer_;
  std::mutex write_mutex_;
  std::atomic<bool> closed_{false};
};

// 命名管道监听器：循环创建实例 + overlapped ConnectNamedPipe，
// 用 stop_event 唤醒阻塞中的 accept。
class WinListener : public internal::IListener {
public:
  explicit WinListener(const std::string& endpoint) : endpoint_(utf8ToWide(endpoint)) {
    stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  }

  ~WinListener() override {
    stop();
    if (stop_event_) CloseHandle(stop_event_);
  }

  bool accept(std::unique_ptr<internal::IChannel>& out) override {
    while (!stopped_.load()) {
      HANDLE pipe = CreateNamedPipeW(
          endpoint_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
          PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
          PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, nullptr);
      if (pipe == INVALID_HANDLE_VALUE) return false;

      HANDLE conn_evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      OVERLAPPED ov{};
      ov.hEvent = conn_evt;
      const BOOL ok = ConnectNamedPipe(pipe, &ov);
      if (!ok) {
        const DWORD err = GetLastError();
        if (err == ERROR_IO_PENDING) {
          HANDLE handles[2] = {conn_evt, stop_event_};
          const DWORD w = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
          if (w == WAIT_OBJECT_0 + 1) {  // stop
            CancelIoEx(pipe, &ov);
            DWORD got = 0;
            GetOverlappedResult(pipe, &ov, &got, TRUE);
            CloseHandle(conn_evt);
            CloseHandle(pipe);
            return false;
          }
          if (w != WAIT_OBJECT_0) {
            CloseHandle(conn_evt);
            CloseHandle(pipe);
            continue;
          }
        } else if (err == ERROR_PIPE_CONNECTED) {
          // 客户端在 CreateNamedPipe 与 ConnectNamedPipe 之间已连上。
        } else {
          CloseHandle(conn_evt);
          CloseHandle(pipe);
          continue;
        }
      }
      CloseHandle(conn_evt);
      out = std::make_unique<WinChannel>(pipe);
      return true;
    }
    return false;
  }

  void stop() override {
    if (stopped_.exchange(true)) return;
    SetEvent(stop_event_);
  }

private:
  std::wstring endpoint_;
  HANDLE stop_event_ = nullptr;
  std::atomic<bool> stopped_{false};
};

} // namespace

std::string rpcEndpoint(std::string_view name) {
  return "\\\\.\\pipe\\" + std::string(name);
}

std::unique_ptr<IRpcServer> createRpcServer(JsonRpcDispatcher& dispatcher,
                                            const std::string& endpoint,
                                            Error& error) {
  (void)dispatcher;  // 桩分支（无 nlohmann）不使用
  (void)endpoint;
  (void)error;
#ifdef APPFW_HAS_NLOHMANN
  return std::make_unique<internal::RpcServerCore>(
      dispatcher, std::make_unique<WinListener>(endpoint));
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
  const std::wstring wide = utf8ToWide(endpoint);
  HANDLE pipe = INVALID_HANDLE_VALUE;
  // 服务端 start() 后首个实例可能尚未创建（FILE_NOT_FOUND），
  // 或接受一个连接后正在创建下一个实例（PIPE_BUSY）——两者都重试。
  for (int attempt = 0; attempt < 100; ++attempt) {
    pipe = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (pipe != INVALID_HANDLE_VALUE) break;
    const DWORD err = GetLastError();
    if (err == ERROR_PIPE_BUSY) {
      if (!WaitNamedPipeW(wide.c_str(), 500)) {
        error.message = "rpc endpoint '" + endpoint + "' busy, wait timed out";
        return nullptr;
      }
      continue;
    }
    if (err == ERROR_FILE_NOT_FOUND) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      continue;
    }
    error.message =
        "failed to connect to rpc endpoint '" + endpoint + "': " + std::to_string(err);
    return nullptr;
  }
  if (pipe == INVALID_HANDLE_VALUE) {
    error.message = "failed to connect to rpc endpoint '" + endpoint + "'";
    return nullptr;
  }
  DWORD mode = PIPE_READMODE_BYTE;
  SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);
  return std::make_unique<internal::RpcClientCore>(std::make_unique<WinChannel>(pipe));
#else
  error.message = "RPC transport requires nlohmann JSON (APPFW_USE_NLOHMANN=OFF)";
  return nullptr;
#endif
}

} // namespace appfw

#endif // _WIN32
