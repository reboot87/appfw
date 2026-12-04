#pragma once
#include <core/core_api.h>

namespace appfw {

// 进程级优雅停止标志。
//
// requestStop() 线程安全且异步信号安全（仅对一个 atomic 做 release store）；
// 信号/控制台处理器只调用它，不分配、不加锁、不记日志——遵守异步信号安全纪律，
// 因为 logger / mutex / 动态分配都不是异步信号安全的。
CORE_API void requestStop();
CORE_API bool isStopRequested();

// 安装平台停止信号处理（幂等，只装一次）：
//   POSIX   → SIGINT / SIGTERM
//   Windows → CTRL_C_EVENT / CTRL_CLOSE_EVENT / CTRL_BREAK_EVENT
// 返回是否安装成功（失败不致命，仅失去信号触发停止的能力）。
CORE_API bool installStopSignalHandler();

// 仅供测试重置进程级停止标志；生产代码不应调用。
CORE_API void resetStopForTesting();

} // namespace appfw
