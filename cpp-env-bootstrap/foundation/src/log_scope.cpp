#include <foundation/log_scope.h>

namespace foundation {
namespace {

thread_local ILogger* t_current = nullptr;

ILogger& fallbackLogger() {
  static NullLogger instance;
  return instance;
}

} // namespace

ScopedLogger::ScopedLogger(ILogger& logger) : previous_(t_current) {
  t_current = &logger;
}

ScopedLogger::~ScopedLogger() {
  t_current = previous_;
}

ILogger& ScopedLogger::current() {
  return t_current ? *t_current : fallbackLogger();
}

} // namespace foundation
