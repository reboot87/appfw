#pragma once

#include <foundation/foundation_api.h>
#include <foundation/result.h>

#include <string>

namespace appfw {

// 崩溃捕获配置。dumpDirectory 在安装时创建；留空表示不落盘（仅安装处理链）。
struct CrashHandlerConfig {
  std::string dumpDirectory = "crashes";
  std::string appVersion;
  std::string commitHash;
  std::string applicationName = "appfw";
  // 是否接管 std::terminate（未捕获异常）。默认开启。
  bool captureTerminate = true;
};

// 安装全局崩溃处理：
//   Windows：SetUnhandledExceptionFilter + MiniDumpWriteDump（同时写同名 .txt 元信息）；
//   POSIX：SIGSEGV/SIGABRT/SIGFPE/SIGILL/SIGBUS + backtrace 文本报告。
// 处理函数内不分配内存、不取锁，只使用安装阶段预分配的状态。
// 失败返回 false 并通过 error 说明原因（已安装时重复调用会先卸载旧配置）。
APPFW_API bool installCrashHandler(const CrashHandlerConfig& config,
                                   Error& error);

// 卸载崩溃处理并恢复上一次的处理器；未安装时无操作。
APPFW_API void uninstallCrashHandler();

// 当前是否已安装。
APPFW_API bool crashHandlerInstalled() noexcept;

} // namespace appfw
