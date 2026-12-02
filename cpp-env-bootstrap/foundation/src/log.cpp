#include <foundation/log.h>
#include <iostream>
#include <mutex>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace appfw {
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

#ifdef _WIN32
// 把 UTF-8 字符串转成宽字符再交给 OutputDebugStringW，避免中文在调试器里乱码。
static std::wstring utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int len = MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                static_cast<int>(s.size()), nullptr, 0);
  if (len <= 0) return {};
  std::wstring w(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(),
                      static_cast<int>(s.size()), &w[0], len);
  return w;
}
#endif

void emit(const std::string& context, int level, std::string_view msg) {
  std::lock_guard<std::mutex> lock(g_out_mutex);
  std::string line = "[" + std::string(tagOf(level)) + "] ";
  if (!context.empty()) line += "[" + context + "] ";
  line += std::string(msg);
#ifdef _WIN32
  // 注意：不要把换行追加进 line —— 否则下面 std::cout << line << "\n"
  // 会在 Windows 上每行多出一个空行。调试器输出单独拼一份带换行、宽字符的。
  OutputDebugStringW(utf8ToWide(line + "\n").c_str());
#endif
  std::cout << line << "\n";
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

} // namespace appfw
