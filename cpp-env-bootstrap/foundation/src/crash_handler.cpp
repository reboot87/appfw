#include <foundation/crash_handler.h>

#include <foundation/file_utils.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
#include <ctime>
#if defined(__linux__) || defined(__APPLE__)
#include <execinfo.h>
#define APPFW_HAS_BACKTRACE 1
#endif
#endif

namespace appfw {
namespace {

// 崩溃处理期间禁止分配/取锁：所有状态在安装阶段准备好，
// 处理函数只读写预分配的静态缓冲区。

std::mutex g_stateMutex;
std::atomic<bool> g_installed{false};
std::atomic<bool> g_handling{false};

std::string g_dumpDirectory;
std::string g_appName;
std::string g_appVersion;
std::string g_commitHash;

#ifdef _WIN32

std::wstring g_dumpDirectoryWide;
LPTOP_LEVEL_EXCEPTION_FILTER g_previousFilter = nullptr;
std::terminate_handler g_previousTerminate = nullptr;

wchar_t* appendWide(wchar_t* out, wchar_t* end, const wchar_t* text) {
  while (text != nullptr && *text != L'\0' && out < end) *out++ = *text++;
  return out;
}

wchar_t* appendWideNumber(wchar_t* out, wchar_t* end, unsigned long long value,
                          int minDigits) {
  wchar_t digits[32];
  int count = 0;
  do {
    digits[count++] = static_cast<wchar_t>(L'0' + (value % 10));
    value /= 10;
  } while (value != 0);
  while (count < minDigits) digits[count++] = L'0';
  while (count > 0 && out < end) *out++ = digits[--count];
  return out;
}

char* appendText(char* out, char* end, const char* text) {
  while (text != nullptr && *text != '\0' && out < end) *out++ = *text++;
  return out;
}

char* appendHex(char* out, char* end, unsigned long long value) {
  static const char kDigits[] = "0123456789ABCDEF";
  char digits[32];
  int count = 0;
  do {
    digits[count++] = kDigits[value & 0xF];
    value >>= 4;
  } while (value != 0);
  while (count > 0 && out < end) *out++ = digits[--count];
  return out;
}

char* appendDecimal(char* out, char* end, unsigned long long value) {
  char digits[32];
  int count = 0;
  do {
    digits[count++] = static_cast<char>('0' + (value % 10));
    value /= 10;
  } while (value != 0);
  while (count > 0 && out < end) *out++ = digits[--count];
  return out;
}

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

// 处理函数内使用固定缓冲区，避免栈耗尽与堆分配。
wchar_t g_pathBuffer[2048];
wchar_t g_metaBuffer[2048];
char g_metaText[2048];

// 生成 dump/meta 路径：<dir>/crash_YYYYMMDD_HHMMSS_pid_tick.dmp|.txt
bool buildCrashPaths() {
  SYSTEMTIME now;
  GetLocalTime(&now);

  wchar_t* end = g_pathBuffer + (sizeof(g_pathBuffer) / sizeof(wchar_t)) - 1;
  wchar_t* out = g_pathBuffer;
  out = appendWide(out, end, g_dumpDirectoryWide.c_str());
  if (out == g_pathBuffer) return false;
  if (out[-1] != L'\\' && out[-1] != L'/') out = appendWide(out, end, L"\\");
  out = appendWide(out, end, L"crash_");
  out = appendWideNumber(out, end, now.wYear, 4);
  out = appendWideNumber(out, end, now.wMonth, 2);
  out = appendWideNumber(out, end, now.wDay, 2);
  out = appendWide(out, end, L"_");
  out = appendWideNumber(out, end, now.wHour, 2);
  out = appendWideNumber(out, end, now.wMinute, 2);
  out = appendWideNumber(out, end, now.wSecond, 2);
  out = appendWide(out, end, L"_");
  out = appendWideNumber(out, end, GetCurrentProcessId(), 1);
  out = appendWide(out, end, L"_");
  out = appendWideNumber(out, end, GetTickCount64(), 1);
  if (out >= end) return false;
  const std::size_t baseLength = static_cast<std::size_t>(out - g_pathBuffer);
  if (baseLength + 8 >= sizeof(g_metaBuffer) / sizeof(wchar_t)) return false;

  // 元信息路径 = 基名 + .txt
  std::memcpy(g_metaBuffer, g_pathBuffer, baseLength * sizeof(wchar_t));
  wchar_t* metaOut = g_metaBuffer + baseLength;
  wchar_t* metaEnd = g_metaBuffer + (sizeof(g_metaBuffer) / sizeof(wchar_t)) - 1;
  metaOut = appendWide(metaOut, metaEnd, L".txt");
  if (metaOut >= metaEnd) return false;
  *metaOut = L'\0';

  // dump 路径 = 基名 + .dmp
  out = appendWide(out, end, L".dmp");
  if (out >= end) return false;
  *out = L'\0';
  return true;
}

bool writeMinidump(const wchar_t* path, EXCEPTION_POINTERS* info) {
  HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;

  MINIDUMP_EXCEPTION_INFORMATION exceptionInfo{};
  MINIDUMP_EXCEPTION_INFORMATION* exceptionInfoPtr = nullptr;
  if (info != nullptr) {
    exceptionInfo.ThreadId = GetCurrentThreadId();
    exceptionInfo.ExceptionPointers = info;
    exceptionInfo.ClientPointers = FALSE;
    exceptionInfoPtr = &exceptionInfo;
  }

  const auto dumpType =
      static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo);
  const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
                                    file, dumpType, exceptionInfoPtr, nullptr,
                                    nullptr);
  CloseHandle(file);
  if (!ok) DeleteFileW(path);
  return ok != FALSE;
}

void writeMetadata(const char* reason, EXCEPTION_POINTERS* info) {
  char* end = g_metaText + sizeof(g_metaText) - 1;
  char* out = g_metaText;
  out = appendText(out, end, "reason=");
  out = appendText(out, end, reason);
  out = appendText(out, end, "\napp=");
  out = appendText(out, end, g_appName.c_str());
  out = appendText(out, end, "\nversion=");
  out = appendText(out, end, g_appVersion.c_str());
  out = appendText(out, end, "\ncommit=");
  out = appendText(out, end, g_commitHash.c_str());
  out = appendText(out, end, "\npid=");
  out = appendDecimal(out, end, GetCurrentProcessId());
  out = appendText(out, end, "\nthread=");
  out = appendDecimal(out, end, GetCurrentThreadId());
  out = appendText(out, end, "\ntime=");
  out = appendDecimal(out, end,
                      static_cast<unsigned long long>(GetTickCount64()));
  if (info != nullptr && info->ExceptionRecord != nullptr) {
    out = appendText(out, end, "\nexception=0x");
    out = appendHex(out, end, info->ExceptionRecord->ExceptionCode);
    out = appendText(out, end, "\naddress=0x");
    out = appendHex(out, end,
                    reinterpret_cast<std::uintptr_t>(
                        info->ExceptionRecord->ExceptionAddress));
  }
  out = appendText(out, end, "\n");

  HANDLE file = CreateFileW(g_metaBuffer, GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(file, g_metaText, static_cast<DWORD>(out - g_metaText), &written,
            nullptr);
  CloseHandle(file);
}

LONG WINAPI crashExceptionFilter(EXCEPTION_POINTERS* info) {
  if (!g_installed.load(std::memory_order_acquire) ||
      g_handling.exchange(true, std::memory_order_acq_rel)) {
    if (g_previousFilter != nullptr && g_previousFilter != crashExceptionFilter) {
      return g_previousFilter(info);
    }
    return EXCEPTION_CONTINUE_SEARCH;
  }
  if (buildCrashPaths()) {
    writeMinidump(g_pathBuffer, info);
    writeMetadata("unhandled-exception", info);
  }
  if (g_previousFilter != nullptr && g_previousFilter != crashExceptionFilter) {
    return g_previousFilter(info);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

void crashTerminateHandler() {
  if (g_installed.load(std::memory_order_acquire) &&
      !g_handling.exchange(true, std::memory_order_acq_rel)) {
    if (buildCrashPaths()) {
      writeMinidump(g_pathBuffer, nullptr);
      writeMetadata("std::terminate", nullptr);
    }
  }
  std::_Exit(3);
}

#else // POSIX

struct sigaction g_previousActions[5];
int g_installedSignals[5] = {0, 0, 0, 0, 0};
std::size_t g_installedSignalCount = 0;
std::terminate_handler g_previousTerminate = nullptr;

char g_pathBuffer[1024];
char g_reportText[2048];

char* appendText(char* out, char* end, const char* text) {
  while (text != nullptr && *text != '\0' && out < end) *out++ = *text++;
  return out;
}

char* appendDecimal(char* out, char* end, unsigned long long value) {
  char digits[32];
  int count = 0;
  do {
    digits[count++] = static_cast<char>('0' + (value % 10));
    value /= 10;
  } while (value != 0);
  while (count > 0 && out < end) *out++ = digits[--count];
  return out;
}

void writeAll(int fd, const char* data, std::size_t size) {
  while (size > 0) {
    const ssize_t written = ::write(fd, data, size);
    if (written <= 0) {
      if (written < 0 && errno == EINTR) continue;
      return;
    }
    data += written;
    size -= static_cast<std::size_t>(written);
  }
}

bool buildReportPath() {
  char* end = g_pathBuffer + sizeof(g_pathBuffer) - 1;
  char* out = g_pathBuffer;
  out = appendText(out, end, g_dumpDirectory.c_str());
  if (out == g_pathBuffer) return false;
  if (out[-1] != '/') out = appendText(out, end, "/");
  out = appendText(out, end, "crash_");
  out = appendDecimal(out, end, static_cast<unsigned long long>(::getpid()));
  out = appendText(out, end, "_");
  out = appendDecimal(out, end,
                      static_cast<unsigned long long>(::time(nullptr)));
  out = appendText(out, end, ".txt");
  if (out >= end) return false;
  *out = '\0';
  return true;
}

void writeReport(int signalNumber, const char* reason) {
  if (!buildReportPath()) return;
  const int fd = ::open(g_pathBuffer, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return;

  char* end = g_reportText + sizeof(g_reportText) - 1;
  char* out = g_reportText;
  out = appendText(out, end, "reason=");
  out = appendText(out, end, reason);
  out = appendText(out, end, "\napp=");
  out = appendText(out, end, g_appName.c_str());
  out = appendText(out, end, "\nversion=");
  out = appendText(out, end, g_appVersion.c_str());
  out = appendText(out, end, "\ncommit=");
  out = appendText(out, end, g_commitHash.c_str());
  out = appendText(out, end, "\npid=");
  out = appendDecimal(out, end, static_cast<unsigned long long>(::getpid()));
  if (signalNumber != 0) {
    out = appendText(out, end, "\nsignal=");
    out = appendDecimal(out, end,
                        static_cast<unsigned long long>(signalNumber));
  }
  out = appendText(out, end, "\nbacktrace:\n");
  writeAll(fd, g_reportText, static_cast<std::size_t>(out - g_reportText));

#ifdef APPFW_HAS_BACKTRACE
  void* frames[64];
  const int frameCount = ::backtrace(frames, 64);
  if (frameCount > 0) ::backtrace_symbols_fd(frames, frameCount, fd);
#endif
  ::close(fd);
}

extern "C" void crashSignalHandler(int signalNumber) {
  if (g_installed.load(std::memory_order_acquire) &&
      !g_handling.exchange(true, std::memory_order_acq_rel)) {
    char reason[32];
    char* end = reason + sizeof(reason) - 1;
    char* out = appendText(reason, end, "signal");
    out = appendDecimal(out, end,
                        static_cast<unsigned long long>(signalNumber));
    *out = '\0';
    writeReport(signalNumber, reason);
  }
  ::signal(signalNumber, SIG_DFL);
  ::raise(signalNumber);
}

void crashTerminateHandler() {
  if (g_installed.load(std::memory_order_acquire) &&
      !g_handling.exchange(true, std::memory_order_acq_rel)) {
    writeReport(0, "std::terminate");
  }
  std::abort();
}

#endif

// 调用方必须持有 g_stateMutex（或处于单线程初始化阶段）。
void restoreHandlersLocked() {
#ifdef _WIN32
  SetUnhandledExceptionFilter(g_previousFilter);
  g_previousFilter = nullptr;
  std::set_terminate(g_previousTerminate);
  g_previousTerminate = nullptr;
#else
  for (std::size_t i = 0; i < g_installedSignalCount; ++i) {
    sigaction(g_installedSignals[i], &g_previousActions[i], nullptr);
  }
  g_installedSignalCount = 0;
  std::set_terminate(g_previousTerminate);
  g_previousTerminate = nullptr;
#endif
}

} // namespace

bool installCrashHandler(const CrashHandlerConfig& config, Error& error) {
  std::lock_guard<std::mutex> lock(g_stateMutex);

  if (g_installed.exchange(false, std::memory_order_acq_rel)) {
    restoreHandlersLocked();
  }

  if (!config.dumpDirectory.empty() && !ensureDirectory(config.dumpDirectory)) {
    error = Error{"cannot create crash dump directory: " + config.dumpDirectory};
    return false;
  }

  g_dumpDirectory = config.dumpDirectory;
  g_appName = config.applicationName;
  g_appVersion = config.appVersion;
  g_commitHash = config.commitHash;

#ifdef _WIN32
  g_dumpDirectoryWide = utf8ToWide(g_dumpDirectory);
  g_handling.store(false, std::memory_order_release);
  g_previousFilter = SetUnhandledExceptionFilter(crashExceptionFilter);
  if (g_previousFilter == crashExceptionFilter) g_previousFilter = nullptr;
  if (config.captureTerminate) {
    g_previousTerminate = std::set_terminate(crashTerminateHandler);
  }
#else
  g_handling.store(false, std::memory_order_release);
  g_installedSignalCount = 0;
  const int signals[5] = {SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS};
  for (std::size_t i = 0; i < 5; ++i) {
    struct sigaction action {};
    action.sa_handler = crashSignalHandler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    if (sigaction(signals[i], &action, &g_previousActions[i]) != 0) {
      error = Error{"cannot install crash signal handler"};
      for (std::size_t j = 0; j < g_installedSignalCount; ++j) {
        sigaction(g_installedSignals[j], &g_previousActions[j], nullptr);
      }
      g_installedSignalCount = 0;
      return false;
    }
    g_installedSignals[g_installedSignalCount++] = signals[i];
  }
  if (config.captureTerminate) {
    g_previousTerminate = std::set_terminate(crashTerminateHandler);
  }
#endif

  g_installed.store(true, std::memory_order_release);
  return true;
}

void uninstallCrashHandler() {
  std::lock_guard<std::mutex> lock(g_stateMutex);
  if (!g_installed.exchange(false, std::memory_order_acq_rel)) return;
  restoreHandlersLocked();
}

bool crashHandlerInstalled() noexcept {
  return g_installed.load(std::memory_order_acquire);
}

} // namespace appfw
