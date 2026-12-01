#include <foundation/log.h>
#include <iostream>
#include <mutex>
#include <string>

namespace foundation::log {
namespace {

std::mutex g_mutex;
Level g_level = Level::Debug;
std::string g_context;

const char* levelTag(Level level) {
  switch (level) {
    case Level::Debug: return "DEBUG";
    case Level::Info:  return "INFO";
    case Level::Warn:  return "WARN";
    case Level::Error: return "ERROR";
    case Level::Fatal: return "FATAL";
  }
  return "?";
}

void write(Level level, std::string_view msg) {
  if (level < g_level) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  std::string out = "[" + std::string(levelTag(level)) + "] ";
  if (!g_context.empty()) out += "[" + g_context + "] ";
  out += std::string(msg);
#ifdef _WIN32
  out += "\n";
  OutputDebugStringA(out.c_str());
#endif
  std::cout << out << "\n";
}

} // namespace

void debug(std::string_view msg) { write(Level::Debug, msg); }
void info(std::string_view msg)  { write(Level::Info, msg); }
void warn(std::string_view msg)  { write(Level::Warn, msg); }
void error(std::string_view msg) { write(Level::Error, msg); }
void fatal(std::string_view msg) { write(Level::Fatal, msg); }

void setLevel(Level level) { g_level = level; }
Level level() { return g_level; }

void setContext(std::string_view context) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_context = context;
}
void clearContext() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_context.clear();
}

} // namespace foundation::log
