#pragma once

#include <foundation/cancellation_token.h>
#include <foundation/foundation_api.h>
#include <foundation/result.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace appfw {

struct ProcessOptions {
  std::string executable;                       // 必填
  std::vector<std::string> arguments;           // 不含 argv[0]
  std::string workingDirectory;                 // 空表示继承
  bool inheritEnvironment = true;
  std::vector<std::pair<std::string, std::string>> environment; // 额外变量
  bool createNoWindow = true;
  std::size_t maxBufferedOutputBytes = 4 * 1024 * 1024; // 无回调时 stdout/stderr 各自上限
  std::function<void(bool isStderr, const char* data, std::size_t size)> onOutput; // 可选流式回调
};

struct ProcessResult {
  int exitCode = -1;
  std::string standardOutput;
  std::string standardError;
};

// 运行到退出。timeoutMs==0 表示不限时（仍受 cancellation 约束）。
// stdinData 在启动后写入并关闭；timeout/cancel 时终止进程并返回 Error。
// 未设置 onOutput 时按 maxBufferedOutputBytes 缓冲；超限则终止进程并返回 Error（消息含 "output exceeds"）。
APPFW_API Result<ProcessResult> runProcess(const ProcessOptions& options,
                                           std::uint32_t timeoutMs,
                                           std::string_view stdinData = {},
                                           CancellationToken cancellationToken = {});

} // namespace appfw
