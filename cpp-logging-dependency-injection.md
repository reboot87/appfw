# 日志用依赖注入：不同场景注入不同实现

> 需求变化：上一版假设"日志唯一实现、永远不变"，所以用了 foundation 全局函数。
> 现在明确"不同场景用不同日志"——唯一实现假设不成立，正解是**依赖注入（DI）**。

---

## 0. 三种做法的本质区别

| 做法 | 依赖怎么来的 | 问题 / 优点 |
|---|---|---|
| **全局函数**（上一版 foundation） | `LOG_INFO(...)` 硬编码 | ❌ 无法替换实现；测试无法隔离 |
| **Service Locator**（第一版服务注册表） | `registry.acquire<ILogger>("core.logger")` | ❌ 隐藏依赖、字符串 key、拿不到要兜底 |
| **依赖注入（本版）** | 构造时显式传入 `ILogger&` | ✅ 依赖可见、可替换、易测试 |

**核心区别**：
- Service Locator 是"我自己去拿"——依赖被隐藏，调用者不知道需要什么
- 依赖注入是"别人给我"——依赖写在签名里，一眼看清

---

## 1. 架构：foundation 定义接口，外部注入实现

```
┌──────────────────────────────────────────────┐
│ Composition Root（main）—— 决定注入哪个实现   │
│   auto logger = makeLogger(scene);           │
│   Application app(*logger);                  │
├──────────────────────────────────────────────┤
│ core.dll / 插件 —— 只依赖 ILogger 接口        │
│   PluginManager(ILogger&)                    │
│   PluginContext{ services, logger }          │
├──────────────────────────────────────────────┤
│ foundation —— 接口定义 + 默认实现             │
│   ILogger · StdoutLogger · NullLogger        │
│   场景实现：FileLogger / SyslogLogger / ...   │
└──────────────────────────────────────────────┘
```

**关键**：接口定义在 foundation（所有层都要用），实现由外部提供并注入。**core 不查找、不创建日志**。

---

## 2. 接口设计（`foundation/log.h`）

```cpp
namespace foundation {

class ILogger {
public:
  virtual ~ILogger() = default;
  virtual void debug(std::string_view msg) = 0;
  virtual void info(std::string_view msg) = 0;
  virtual void warn(std::string_view msg) = 0;
  virtual void error(std::string_view msg) = 0;
  virtual void fatal(std::string_view msg) = 0;

  // 派生带上下文的子 logger（替代全局 context），避免全局状态
  virtual std::shared_ptr<ILogger> withContext(std::string_view context) = 0;
};

// foundation 自带的默认实现，保证永远有得用
class StdoutLogger final : public ILogger { /* ... */ };
class NullLogger final : public ILogger { /* 全部 no-op */ };

} // namespace foundation
```

**为什么用虚接口**：运行时根据场景选实现。虚调用开销对日志可忽略（日志本身是 IO 密集）。

**`withContext` 的作用**：`auto log = logger->withContext("network");` 得到一个带前缀的子 logger——替代上一版的全局 `setContext`，彻底消除全局状态。

---

## 3. 注入链：从 main 到插件

### 3.1 Composition Root（main）—— 唯一决定实现的地方

```cpp
int main() {
  // 根据场景选择实现：这里集中决定，全程序只有这一处
  std::unique_ptr<foundation::ILogger> logger = makeLoggerForScene();

  Application app(*logger);   // 注入 core
  return app.run();
}

std::unique_ptr<foundation::ILogger> makeLoggerForScene() {
#ifdef DEV_MODE
  return std::make_unique<foundation::StdoutLogger>();
#elif defined(EMBEDDED)
  return std::make_unique<foundation::NullLogger>();
#else
  return std::make_unique<FileLogger>("app.log");
#endif
}
```

### 3.2 core 通过构造函数接收

```cpp
class Application {
public:
  explicit Application(foundation::ILogger& logger) : logger_(logger) {}
  int run() {
    logger_.info("app started");
    // 把 logger 传给插件
  }
private:
  foundation::ILogger& logger_;
};
```

### 3.3 插件通过 PluginContext 接收

插件不能自己 `acquire` 日志（那是 Service Locator），而是由注入链传进去：

```cpp
struct PluginContext {
  ServiceRegistry& services;
  foundation::ILogger& logger;
};

class IPlugin {
  virtual bool initialize(const PluginContext& ctx) = 0;
  //                              ^ logger 在这里显式传入
};

class NetworkPlugin : public IPlugin {
  bool initialize(const PluginContext& ctx) override {
    auto log = ctx.logger.withContext("network");
    log->info("initializing");
    if (!ctx.services.has("core.event_bus")) {
      log->error("event bus missing");
      return false;
    }
    return true;
  }
};
```

**注入链**：`main → Application → PluginManager → PluginContext → 插件`。每一层都显式传递，依赖清晰可见。

---

## 4. 不同场景的实现举例

| 场景 | 注入的 ILogger 实现 |
|---|---|
| 本地开发 | `StdoutLogger`（彩色输出到控制台） |
| 单元测试 | `CapturingLogger`（内存捕获，断言日志内容） |
| 生产服务 | `FileLogger` + `SyslogLogger` 组合 |
| 嵌入式 / 性能模式 | `NullLogger`（零开销） |
| GUI 应用 | `QtLogger`（输出到界面日志面板） |

**测试的价值**：注入 `CapturingLogger` 后，可以直接断言"插件初始化失败时写了 error 日志"——这是全局函数方案做不到的。

---

## 5. 为什么不回到插件化日志（第一版）

| 维度 | DI（本版） | 插件化日志（第一版） |
|---|---|---|
| 替换时机 | **启动时**决定（Composition Root） | 运行时装卸 |
| 复杂度 | 接口 + 构造注入 | setSink + 缓冲 + 两阶段加载 |
| 依赖可见性 | 签名里写明 | 隐藏在注册表 |
| 适用场景 | 不同构建/部署/测试换实现 | 运行时热替换实现 |
| 鸡生蛋问题 | 无（注入的对象在main就建好） | 有（需要缓冲和注入机制） |

**"不同场景用不同日志"通常是启动时决定**（不同构建、不同部署、不同测试），不是运行时热切换——所以 DI 足够，不需要插件那套机制。

---

## 6. 配置也用同样的方式

```cpp
class IConfig {
  virtual std::string getString(std::string_view key, std::string_view def) = 0;
  virtual int getInt(std::string_view key, int def) = 0;
};

struct PluginContext {
  ServiceRegistry& services;
  foundation::ILogger& logger;
  foundation::IConfig& config;   // 配置也注入
};
```

场景差异：开发用 `FileConfig`（读本地文件），测试用 `MapConfig`（内存 map），生产用 `EnvConfig`（环境变量）+ 远程配置。**同一套代码，main 里换实现。**

---

## 7. 纪律与“传参变多”的处理

1. **接口在 foundation，实现由外部注入** —— core 和插件都只认接口
2. **不查找日志实现** —— 不出现 `acquire<ILogger>()`；全局可变的 `LOG_*` 禁止，但允许显式作用域内的 `logInfo()` / `logError()`
3. **Composition Root 唯一决定实现** —— 全程序只有 main 一处 `new` 具体日志类

### 7.1 作用域 logger：减少层层传参

依赖显式传递的代价是调用链变长。解决方式不是回到全局函数，而是**在边界处注入一次，然后设置作用域**：

```cpp
// main.cpp：Composition Root 仍然显式注入
foundation::ScopedLogger logScope(*logger);
return core::runApplication(*logger, config);
```

```cpp
// 插件边界：仍然从 PluginContext 拿到 logger
logger_ = ctx.logger.withContext(info_.name);
foundation::ScopedLogger scope(*logger_);

// 深层辅助函数不再需要 logger 参数
if (!subscribeToReady(ctx.services)) {
  foundation::logError("core.event_bus not available");
  return false;
}
```

`foundation::logInfo()` / `logError()` 等函数从 `ScopedLogger::current()` 取当前作用域的 logger。没有作用域时回退到 `NullLogger`，不会崩。

**这和旧全局函数的区别**：

| 旧全局 `LOG_*` | 作用域 logger |
|---|---|
| 全局可变状态（level/context/sink） | 无可变全局状态，只有当前作用域指针 |
| 谁都能改，影响所有人 | 由 Composition Root / 插件边界显式设置 |
| 测试污染严重 | 测试可设置自己的 `CapturingLogger` 作用域 |
| 依赖隐藏且无生命周期 | RAII 管理，离开作用域自动恢复 |

### 7.2 使用边界

- ✅ 适合：同一个模块内部的深层辅助函数，避免把 logger 传五六层
- ✅ 适合：`main()` 和 `initialize()` 这类边界函数设置一次作用域
- ❌ 不适合：跨模块公共 API —— 公共签名仍应显式写 `ILogger&` 或 `PluginContext`
- ❌ 不适合：异步回调直接依赖作用域 —— 应捕获 `shared_ptr<ILogger>` / `weak_ptr<ILogger>`
- ⚠️ 多线程：`thread_local`，子线程不会继承父线程作用域，需要自己设置

---

## 8. 脚手架重构

| 改动 | 内容 |
|---|---|
| `foundation/log.h` | 改为 `ILogger` 接口 + `StdoutLogger` / `NullLogger` 默认实现 |
| `foundation/log.cpp` | 实现默认 logger（无全局状态） |
| `foundation/log_scope.h/.cpp` | `ScopedLogger` + `logInfo()` / `logError()`，减少层层传参 |
| `core/plugin.h` | `initialize(PluginContext)` 替代 `initialize(ServiceRegistry&)` |
| `core/application.cpp` | `Application(ILogger&, IConfig&)`，注入给插件 |
| `core/src/main.cpp` | Composition Root，按场景选实现并设置根作用域 |
| `plugins/network/` | 用 `ctx.logger.withContext(...)`；辅助函数用作用域日志 |
| `tests/` | 注入 `CapturingLogger` 断言日志内容；验证作用域回退 |

---

## 9. 一句话总结

> **日志实现不由使用方决定——由 main（Composition Root）决定并注入。
> core 和插件只依赖 `ILogger&` 接口，通过构造函数/上下文显式传递；模块内部可用作用域 logger 减少传参；不同场景换实现只改一处。**

---

*本文是日志方案的最终定稿：从"插件化"→"foundation 全局函数"→"依赖注入"三步演进，DI 同时满足"实现可替换"和"依赖可见"。*
