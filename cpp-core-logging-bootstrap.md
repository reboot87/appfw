# core 需要日志，但日志实现在插件里：启动期日志方案

> **历史方案，已被取代**：用户后续明确日志/配置应独立且通过依赖注入切换实现。最终方案见 [`cpp-logging-dependency-injection.md`](cpp-logging-dependency-injection.md)。本文保留用于说明架构演进原因。

> 困境：core 要记录"插件加载失败"，但日志是基础服务插件提供的；
> 而插件加载失败时，日志插件可能还没加载、甚至它自己就是失败的那个。

---

## 0. 问题本质：两个循环依赖

| 循环 | 表现 |
|---|---|
| **时序循环** | core 写日志时，日志插件可能尚未加载 |
| **依赖循环** | 插件 `initialize` 要用日志；日志插件的 `initialize` 也可能要记日志 |

**错误做法**：让 core 内部通过 `registry.acquire<ILogger>()` 拿日志。
原因是：拿不到时怎么办？用空对象吞掉错误？那插件加载失败的日志就永远丢失了——而这正是你最需要日志的时刻。

---

## 1. 解法：两条日志通道 + 一个注入点

```
┌─────────────────────────────────────────────────┐
│ 通道 A：core 内部日志（诊断插件系统本身）        │
│   CoreLog → 内置 sink（stderr/OutputDebugString）│
│   不经服务注册表，永远可用                       │
├─────────────────────────────────────────────────┤
│ 通道 B：业务/插件日志（业务语义）                │
│   插件 → registry.acquire<ILogger>() → 日志插件  │
├─────────────────────────────────────────────────┤
│ 注入点：日志插件加载后 setSink()，两路合并到一处 │
└─────────────────────────────────────────────────┘
```

**三句话**：
1. core 内部日志**直连一个最小 sink**，不查服务注册表 → 无循环、永远可用
2. 日志插件实现 `ILogger`（给业务用）**同时**实现 `ILogSink`（给 core 用），加载后接管 core 的 sink
3. 启动早期日志先缓存在内存，接管时 flush 过去 → 一条不丢

---

## 2. 关键代码

### 2.1 core 头文件：日志契约与门面

```cpp
// include/core/logging.h
#pragma once
#include <core/core_api.h>
#include <string>
#include <string_view>

namespace core {

enum class LogLevel { Debug, Info, Warn, Error, Fatal };

// 日志输出槽：core 只认这个极简接口，不依赖任何日志库
struct ILogSink {
  virtual ~ILogSink() = default;
  virtual void write(LogLevel level, std::string_view message) = 0;
};

// core 内部日志门面 —— 不经过服务注册表
class CORE_API CoreLog {
public:
  static void write(LogLevel level, std::string_view message);
  static void setSink(ILogSink* sink);      // 日志插件接管时调用
  static void clearSink();                  // 插件卸载时回退到内置 sink
  static std::string currentPlugin();       // 崩溃/日志上下文
};

// 便捷宏
#define CORE_LOG_INFO(msg)  core::CoreLog::write(core::LogLevel::Info, msg)
#define CORE_LOG_ERROR(msg) core::CoreLog::write(core::LogLevel::Error, msg)

} // namespace core
```

### 2.2 core 实现：内置 sink + 启动期缓冲

```cpp
// core/src/logging.cpp
#include <core/logging.h>
#include <core/plugin.h>
#include <mutex>
#include <vector>
#include <iostream>
#include <algorithm>

namespace core {
namespace {

// 内置最小 sink：只依赖标准库，core 里永远可用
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
ILogSink* g_sink = nullptr;                       // nullptr → 用内置 sink

struct BufferedLine { LogLevel level; std::string message; };
std::vector<BufferedLine> g_buffer;               // 启动期缓冲
constexpr size_t kMaxBuffered = 256;

} // namespace

void CoreLog::write(LogLevel level, std::string_view message) {
  std::lock_guard<std::mutex> lock(g_mutex);
  std::string ctx = currentPlugin();
  std::string full = ctx.empty()
    ? std::string(message)
    : "[" + ctx + "] " + std::string(message);

  if (g_sink) {
    g_sink->write(level, full);
  } else {
    // 还没接管：内置 sink 立即输出 + 存一份供后续 flush
    g_builtin_sink.write(level, full);
    if (g_buffer.size() < kMaxBuffered)
      g_buffer.push_back({level, full});
  }
}

void CoreLog::setSink(ILogSink* sink) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_sink = sink ? sink : &g_builtin_sink;
  // 把启动期日志灌进新 sink，一条不丢
  for (const auto& line : g_buffer)
    g_sink->write(line.level, line.message);
  g_buffer.clear();
}

void CoreLog::clearSink() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_sink = nullptr;
}

std::string CoreLog::currentPlugin() {
  return PluginRegistry::instance().currentPlugin();
}

} // namespace core
```

### 2.3 日志插件：同时实现两个接口

```cpp
// plugins/logging/logging_plugin.cpp
#include <core/plugin.h>
#include <core/logging.h>
#include <memory>

// 给业务插件用的完整日志接口
class ILogger {
public:
  virtual ~ILogger() = default;
  virtual void info(std::string_view msg) = 0;
  virtual void error(std::string_view msg) = 0;
};

// 一个实现同时满足两个角色：业务 ILogger + core 的 ILogSink
class LoggingPlugin final : public core::IPlugin,
                            public ILogger,
                            public core::ILogSink {
public:
  const core::PluginInfo& info() const override { return info_; }

  bool initialize(core::ServiceRegistry& registry) override {
    // 1) 先接管 core 的日志通道（此时 core 日志开始走这里）
    core::CoreLog::setSink(this);

    // 2) 再把完整日志服务注册给业务插件
    registry.registerService<ILogger>("core.logger",
                                      std::unique_ptr<ILogger>(new LoggingPlugin()));
    return true;
  }

  void shutdown() override {
    core::CoreLog::clearSink();   // 回退到内置 sink
  }

  // core::ILogSink
  void write(core::LogLevel level, std::string_view msg) override { /* 写文件/网络 */ }
  // ILogger
  void info(std::string_view msg) override  { write(core::LogLevel::Info, msg); }
  void error(std::string_view msg) override { write(core::LogLevel::Error, msg); }

private:
  core::PluginInfo info_{"logging", "1.0.0", {}};
};
CORE_REGISTER_PLUGIN(LoggingPlugin, "logging", "1.0.0")
```

### 2.4 core 内部这样用

```cpp
// 加载插件失败时 —— 此时日志插件可能还没加载，但日志照样有
auto plugin = PluginRegistry::instance().create(name);
if (!plugin || !plugin->initialize(registry)) {
  CORE_LOG_ERROR("plugin initialize failed: " + name);  // 直连内置 sink
}
```

---

## 3. 加载顺序：日志插件必须最先

日志插件要作为**基础服务层**第一个加载，否则其他插件 `initialize` 时拿不到 `ILogger`。

**推荐做法：两阶段加载**

```cpp
// 阶段 1：基础服务插件（logging / config / serialization）
for (const auto& name : basicServicePlugins()) load(name);

// 阶段 2：其余插件（通信 / 平台 / 业务 / UI）
for (const auto& name : otherPlugins()) load(name);
```

**或用依赖声明**：其他插件的 `PluginInfo.dependencies` 里写 `{"logging"}`，加载器按拓扑排序。

> 注意：即使日志插件加载失败，core 的内置 sink 仍在——系统仍可诊断"日志插件为什么失败"，不会变成黑盒。

---

## 4. 为什么这个设计成立

| 要求 | 怎么满足 |
|---|---|
| core 不依赖日志实现 | 只依赖 `ILogSink` 这个极简接口 |
| core 不链第三方库 | 内置 sink 只用标准库 |
| 启动期日志不丢 | 内存缓冲 256 条，接管时 flush |
| 插件加载失败可诊断 | core 日志永远可用 |
| 日志可替换 | `setSink()` 换实现，其他代码不动 |
| 业务与内核日志可合并 | 两路最终都进日志插件 |

---

## 5. 几种方案对比

| 方案 | 做法 | 评价 |
|---|---|---|
| **本方案（推荐）** | core 内置最小 sink + 插件注入接管 | 无循环、不丢日志、可替换 |
| core 静默丢弃日志 | 拿不到 ILogger 就什么都不做 | ❌ 故障时完全黑盒 |
| 日志库静态链进 core | spdlog 直接进 core | ❌ 违反"core 不链第三方库"，失去可替换性 |
| 全部日志都走 stderr | 不做统一日志 | ❌ 线上无法收集、无法分级 |
| core 与插件各写各的日志 | 两套日志并存 | ⚠️ 可用，但排查时要对照两份日志 |

---

## 6. 落地检查清单

- [ ] core 定义 `ILogSink` 与 `CoreLog` 门面
- [ ] core 内置 sink 只用标准库（Windows 可加 `OutputDebugStringA`）
- [ ] core 内部日志**不**通过服务注册表获取
- [ ] 启动期日志有缓冲，接管时 flush
- [ ] 日志插件同时实现 `ILogger` 和 `ILogSink`
- [ ] 日志插件在基础服务阶段最先加载
- [ ] `shutdown` 时 `clearSink()` 回退，避免悬垂指针
- [ ] 日志插件加载失败时，core 仍能输出诊断信息

---

## 7. 一句话总结

> **core 不"拿"日志，core 自己有一个最小日志出口；日志插件加载后把这个出口接管过去。**
> 接口在 core、实现在插件、注入点连接两者——启动期日志用缓冲兜底，一条不丢。

---

*本文是插件架构系列的日志专题：解决"core 需要日志但日志在插件里"的启动期依赖问题。*
