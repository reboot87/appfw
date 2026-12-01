#include <core/logging.h>
#include <core/plugin.h>
#include <mutex>
#include <vector>
#include <iostream>

namespace core {
namespace {

// 内置最小 sink：只用标准库，core 里永远可用
class BuiltinSink final : public ILogSink {
public:
  void write(LogLevel level, std::string_view message) override {
    const char* tag = "INFO";
    if (level == LogLevel::Warn)  tag = "WARN";
    if (level == LogLevel::Error) tag = "ERROR";
    if (level == LogLevel::Fatal) tag = "FATAL";
#ifdef _WIN32
    std::string line = std::string("[core] [") + tag + "] " + std::string(message) + "\n";
    OutputDebugStringA(line.c_str());
#endif
    std::cerr << "[core] [" << tag << "] " << message << "\n";
  }
};

BuiltinSink g_builtin_sink;
std::mutex g_mutex;
ILogSink* g_sink = nullptr;   // nullptr → 使用内置 sink

struct BufferedLine { LogLevel level; std::string message; };
std::vector<BufferedLine> g_buffer;
constexpr size_t kMaxBuffered = 256;

} // namespace

void CoreLog::write(LogLevel level, std::string_view message) {
  std::string ctx = PluginRegistry::instance().currentPlugin();
  std::string full = ctx.empty()
    ? std::string(message)
    : "[" + ctx + "] " + std::string(message);

  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_sink) {
    g_sink->write(level, full);
  } else {
    g_builtin_sink.write(level, full);
    if (g_buffer.size() < kMaxBuffered)
      g_buffer.push_back({level, full});
  }
}

void CoreLog::setSink(ILogSink* sink) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_sink = sink ? sink : &g_builtin_sink;
  for (const auto& line : g_buffer)
    g_sink->write(line.level, line.message);
  g_buffer.clear();
}

void CoreLog::clearSink() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_sink = nullptr;
}

} // namespace core
