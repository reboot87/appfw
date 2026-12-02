#pragma once
#include <foundation/log.h>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// 测试用日志实现：验证"不同场景注入不同 logger"。
class CapturingLogger final : public foundation::ILogger {
public:
  struct Entry {
    std::string level;
    std::string context;
    std::string message;
  };

  CapturingLogger()
    : entries_(std::make_shared<std::vector<Entry>>()) {}

  // 内部构造 withContext 子 logger 用 —— make_shared 需要 public
  CapturingLogger(std::shared_ptr<std::vector<Entry>> entries, std::string context)
    : entries_(std::move(entries)), context_(std::move(context)) {}

  void debug(std::string_view msg) override { add("DEBUG", msg); }
  void info(std::string_view msg) override { add("INFO", msg); }
  void warn(std::string_view msg) override { add("WARN", msg); }
  void error(std::string_view msg) override { add("ERROR", msg); }
  void fatal(std::string_view msg) override { add("FATAL", msg); }

  std::shared_ptr<foundation::ILogger> withContext(std::string_view context) override {
    std::string next = context_.empty()
      ? std::string(context)
      : (context.empty() ? context_ : context_ + "." + std::string(context));
    return std::make_shared<CapturingLogger>(entries_, std::move(next));
  }

  const std::vector<Entry>& entries() const { return *entries_; }

private:
  void add(std::string level, std::string_view msg) {
    entries_->push_back(Entry{std::move(level), context_, std::string(msg)});
  }

  std::shared_ptr<std::vector<Entry>> entries_;
  std::string context_;
};
