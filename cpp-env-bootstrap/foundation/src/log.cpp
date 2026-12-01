#include <foundation/log.h>
#include <iostream>
#include <mutex>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace foundation {
namespace {

std::mutex g_out_mutex;   // 仅保护 std::cout 串行化，不是日志状态
const char* tagOf(int level) {
  switch (level) {
    case 0: return "DEBUG";
    case 1: return "INFO";
    case 2: return "WARN";
    case 3: return "ERROR";
    case 4: return "FATAL";
  }
  return "?";
}

void emit(const std::string& context, int level, std::string_view msg) {
  std::lock_guard<std::mutex> lock(g_out_mutex);
  std::string out = "[" + std::string(tagOf(level)) + "] ";
  if (!context.empty()) out += "[" + context + "] ";
  out += std::string(msg);
#ifdef _WIN32
  out += "\n";
  OutputDebugStringA(out.c_str());
#endif
  std::cout << out << "\n";
}

} // namespace

StdoutLogger::StdoutLogger(std::string context) : context_(std::move(context)) {}
void StdoutLogger::debug(std::string_view msg) { emit(context_, 0, msg); }
void StdoutLogger::info(std::string_view msg)  { emit(context_, 1, msg); }
void StdoutLogger::warn(std::string_view msg)  { emit(context_, 2, msg); }
void StdoutLogger::error(std::string_view msg) { emit(context_, 3, msg); }
void StdoutLogger::fatal(std::string_view msg) { emit(context_, 4, msg); }

std::shared_ptr<ILogger> StdoutLogger::withContext(std::string_view context) {
  if (context.empty()) {
    return std::make_shared<StdoutLogger>(context_);
  }
  std::string ctx = context_.empty()
    ? std::string(context)
    : context_ + "." + std::string(context);
  return std::make_shared<StdoutLogger>(std::move(ctx));
}

std::shared_ptr<ILogger> NullLogger::withContext(std::string_view) {
  return std::make_shared<NullLogger>();
}

} // namespace foundation
