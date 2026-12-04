#include <core/stop_token.h>
#include <atomic>
#include <mutex>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#endif

namespace appfw {
namespace {

std::atomic<bool> g_stop{false};
std::once_flag g_install_once;
bool g_installed = false;

#if defined(_WIN32)
BOOL WINAPI consoleStopHandler(DWORD type) {
  if (type == CTRL_C_EVENT || type == CTRL_CLOSE_EVENT || type == CTRL_BREAK_EVENT) {
    g_stop.store(true, std::memory_order_release);
    return TRUE;  // 已处理；CTRL_CLOSE_EVENT 下 OS 仍会在约 5s 后强制终止
  }
  return FALSE;
}
#else
extern "C" void posixStopHandler(int) {
  g_stop.store(true, std::memory_order_release);
}
#endif

} // namespace

void requestStop() {
  g_stop.store(true, std::memory_order_release);
}

bool isStopRequested() {
  return g_stop.load(std::memory_order_acquire);
}

void resetStopForTesting() {
  g_stop.store(false, std::memory_order_release);
}

bool installStopSignalHandler() {
  std::call_once(g_install_once, [] {
#if defined(_WIN32)
    g_installed = (SetConsoleCtrlHandler(consoleStopHandler, TRUE) != 0);
#else
    struct sigaction sa{};
    sa.sa_handler = posixStopHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    g_installed = (sigaction(SIGINT, &sa, nullptr) == 0) &&
                  (sigaction(SIGTERM, &sa, nullptr) == 0);
#endif
  });
  return g_installed;
}

} // namespace appfw
