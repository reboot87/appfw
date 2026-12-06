#include "control_server.h"

#include <core/stop_token.h>
#include <foundation/json_rpc.h>
#include <foundation/rpc_transport.h>

#include <chrono>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace appfw {

namespace fs = std::filesystem;

namespace {

#if defined(_WIN32)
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
#endif

long long currentPid() {
#if defined(_WIN32)
  return static_cast<long long>(GetCurrentProcessId());
#else
  return static_cast<long long>(getpid());
#endif
}

std::string nowIso8601Utc() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
  return buf;
}

} // namespace

struct ControlServer::Impl {
  Impl(std::string endpointName, std::string pidfilePath,
       std::string version, std::string commit)
      : endpoint_name(std::move(endpointName)), pidfile_path(std::move(pidfilePath)),
        version(std::move(version)), commit(std::move(commit)),
        pid(currentPid()), started_at(nowIso8601Utc()) {}

  // ---- pidfile 独占锁 ----
  bool acquirePidfile(Error& error) {
    const std::string content = "pid=" + std::to_string(pid) +
                                "\nendpoint=" + endpoint_name +
                                "\nstarted_at=" + started_at + "\n";
#if defined(_WIN32)
    // dwShareMode=0：其他进程再以 CREATE_ALWAYS 打开会得 ERROR_SHARING_VIOLATION。
    // 崩溃残留的 pidfile 没有进程持有句柄 → 可打开并覆盖（stale 清理）。
    const std::wstring wide = utf8ToWide(pidfile_path);
    pid_handle = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (pid_handle == INVALID_HANDLE_VALUE) {
      const DWORD err = GetLastError();
      if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION) {
        error.message = "another instance is already running (pidfile locked: " +
                        pidfile_path + ")";
      } else {
        error.message = "cannot open pidfile '" + pidfile_path + "': " +
                        std::to_string(err);
      }
      return false;
    }
    DWORD wrote = 0;
    WriteFile(pid_handle, content.data(), static_cast<DWORD>(content.size()),
              &wrote, nullptr);
    FlushFileBuffers(pid_handle);  // best-effort
#else
    pid_fd = open(pidfile_path.c_str(), O_RDWR | O_CREAT, 0644);
    if (pid_fd < 0) {
      error.message = "cannot open pidfile '" + pidfile_path + "'";
      return false;
    }
    if (flock(pid_fd, LOCK_EX | LOCK_NB) != 0) {
      close(pid_fd);
      pid_fd = -1;
      error.message = "another instance is already running (pidfile locked: " +
                      pidfile_path + ")";
      return false;
    }
    if (ftruncate(pid_fd, 0) != 0) { /* best-effort */ }
    const ssize_t n = write(pid_fd, content.data(), content.size());
    (void)n;
#endif
    return true;
  }

  void releasePidfile() {
#if defined(_WIN32)
    if (pid_handle != INVALID_HANDLE_VALUE) {
      CloseHandle(pid_handle);
      pid_handle = INVALID_HANDLE_VALUE;
    }
#else
    if (pid_fd >= 0) {
      flock(pid_fd, LOCK_UN);
      close(pid_fd);
      pid_fd = -1;
    }
#endif
    if (locked) {
      std::error_code ec;
      fs::remove(pidfile_path, ec);
      locked = false;
    }
  }

  bool start(Error& error) {
#ifndef APPFW_HAS_NLOHMANN
    (void)error;
    return false;  // 调用方先用 available() 门控；此处仅为防御
#else
    if (!acquirePidfile(error)) return false;
    locked = true;

    dispatcher.registerMethod("app.stop", [this](const json&) -> json {
      requestStop();
      return json{{"stopped", true}, {"pid", pid}};
    });
    dispatcher.registerMethod("app.status", [this](const json&) -> json {
      std::lock_guard<std::mutex> lock(mutex);
      return json{{"pid", pid},           {"version", version},
                  {"commit", commit},     {"started_at", started_at},
                  {"plugins", plugins}};
    });

    server = createRpcServer(dispatcher, rpcEndpoint(endpoint_name), error);
    if (!server) {
      releasePidfile();
      return false;
    }
    if (!server->start(error)) {
      server.reset();
      releasePidfile();
      return false;
    }
    return true;
#endif
  }

  void stop() {
#ifdef APPFW_HAS_NLOHMANN
    if (server) {
      server->stop();
      server.reset();
    }
#endif
    releasePidfile();
  }

  std::string endpoint_name;
  std::string pidfile_path;
  std::string version;
  std::string commit;
  long long pid = 0;
  std::string started_at;

  std::mutex mutex;
  std::vector<std::string> plugins;
  bool locked = false;

#if defined(_WIN32)
  HANDLE pid_handle = INVALID_HANDLE_VALUE;
#else
  int pid_fd = -1;
#endif

#ifdef APPFW_HAS_NLOHMANN
  JsonRpcDispatcher dispatcher;
  std::unique_ptr<IRpcServer> server;
#endif
};

ControlServer::ControlServer(std::string endpoint_name, std::string pidfile_path,
                             std::string version, std::string commit)
    : impl_(std::make_unique<Impl>(std::move(endpoint_name), std::move(pidfile_path),
                                   std::move(version), std::move(commit))) {}

ControlServer::~ControlServer() { stop(); }

bool ControlServer::available() {
#ifdef APPFW_HAS_NLOHMANN
  return true;
#else
  return false;
#endif
}

bool ControlServer::start(Error& error) {
#ifndef APPFW_HAS_NLOHMANN
  error.message = "control channel unavailable (built without json support)";
  return false;
#else
  return impl_->start(error);
#endif
}

void ControlServer::setPlugins(std::vector<std::string> plugins) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->plugins = std::move(plugins);
}

void ControlServer::stop() { impl_->stop(); }

} // namespace appfw
