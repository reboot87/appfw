#pragma once
#include <foundation/foundation_api.h>
#include <memory>
#include <string>
#include <string_view>

namespace foundation {

// 日志接口：core 和插件只依赖它，实现由 Composition Root 注入
class ILogger {
public:
  virtual ~ILogger() = default;
  virtual void debug(std::string_view msg) = 0;
  virtual void info(std::string_view msg) = 0;
  virtual void warn(std::string_view msg) = 0;
  virtual void error(std::string_view msg) = 0;
  virtual void fatal(std::string_view msg) = 0;

  // 派生带上下文的子 logger（替代全局 context，无全局状态）
  virtual std::shared_ptr<ILogger> withContext(std::string_view context) = 0;
};

// 默认实现：保证任何场景都有得用
class FOUNDATION_API StdoutLogger final : public ILogger {
public:
  explicit StdoutLogger(std::string context = "");
  void debug(std::string_view msg) override;
  void info(std::string_view msg) override;
  void warn(std::string_view msg) override;
  void error(std::string_view msg) override;
  void fatal(std::string_view msg) override;
  std::shared_ptr<ILogger> withContext(std::string_view context) override;
private:
  std::string context_;
};

// 空实现：嵌入式/性能模式，零开销
class FOUNDATION_API NullLogger final : public ILogger {
public:
  void debug(std::string_view) override {}
  void info(std::string_view) override {}
  void warn(std::string_view) override {}
  void error(std::string_view) override {}
  void fatal(std::string_view) override {}
  std::shared_ptr<ILogger> withContext(std::string_view) override;
};

} // namespace foundation
