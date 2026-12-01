# 插件架构简化版：同构建、同编译器下的 C++ 原生接口

> 适用前提：**插件都是自己写的、同一次构建、同一套编译选项、同一 CRT**。
> 在这个前提下，前一版文档里的 ABI 红线大部分可以取消——直接用 STL、自定义结构体、C++ 异常、RTTI。

---

## 0. 约束变化带来的简化

| 前一版的约束 | 现在是否可以解除 | 原因 |
|---|---|---|
| 必须 `extern "C"` 导出 | ✅ 解除 | 同编译器，名字修饰一致；直接用 C++ 工厂函数 |
| 禁止 `std::string` / `std::vector` | ✅ 解除 | 同一 CRT，堆一致，跨边界析构安全 |
| 禁止自定义结构体按值传 | ✅ 解除 | 同一编译器，内存布局一致 |
| 禁止 C++ 异常跨边界 | ✅ 解除 | 同一异常模型，可正常 catch |
| 禁止 STL 迭代器 / lambda | ✅ 解除 | ABI 一致，可直接使用 |
| 需要 `Span` / `StringView` 替代 STL | ✅ 解除 | 直接用 `std::string_view` / `std::span`（C++17/20） |
| 导出宏 + 版本协商 | ⚠️ 保留但简化 | 同构建可固定 API 版本，但保留检查便于演进 |
| **依赖单向（插件 → core）** | ❌ 必须保留 | 这是架构约束，不是 ABI 约束 |
| **头文件分层** | ❌ 必须保留 | 编译防火墙，防止内部细节泄漏 |
| **服务注册表 / 事件总线** | ❌ 必须保留 | 插件解耦的核心机制 |
| **生命周期管理** | ❌ 必须保留 | 初始化/关闭顺序依然要管 |

**一句话**：解除的是"跨厂商 ABI 兼容"的枷锁，保留的是"模块解耦"的架构纪律。

---

## 1. 仍然必须守住的架构纪律

即使全是自己的代码，下面四条仍然不能破：

1. **core 不 `#include` 任何插件头文件** —— 依赖方向必须单向
2. **插件之间不直接 `#include` 彼此头文件** —— 通过服务注册表或事件总线通信
3. **接口定义在 `include/core/`，内部实现在 `core/internal/`** —— 编译防火墙
4. **每个插件只暴露一个工厂入口** —— 便于统一管理生命周期

---

## 2. 简化的接口设计

### 2.1 导出宏（`core_api.h`）

同构建下仍然需要它，但只用于符号可见性（Windows 上导出类必须），版本协商可以固定：

```cpp
#pragma once
#ifdef _WIN32
  #ifdef CORE_BUILDING
    #define CORE_API __declspec(dllexport)
  #else
    #define CORE_API __declspec(dllimport)
  #endif
#else
  #define CORE_API __attribute__((visibility("default")))
#endif

namespace core {
constexpr int kApiVersion = 1;   // 同构建下固定即可
}
```

### 2.2 插件接口（`plugin.h`）—— 直接用 STL

```cpp
#pragma once
#include <core/core_api.h>
#include <string>
#include <vector>
#include <memory>

namespace core {

class ServiceRegistry;
struct PluginInfo {
  std::string name;
  std::string version;
  std::vector<std::string> dependencies;   // 直接用 STL
  int api_version = kApiVersion;
};

class CORE_API IPlugin {
public:
  virtual ~IPlugin() = default;
  virtual const PluginInfo& info() const = 0;
  virtual bool initialize(ServiceRegistry& registry) = 0;
  virtual void shutdown() = 0;
};

// C++ 工厂，不再需要 extern "C"
using PluginFactory = std::unique_ptr<IPlugin> (*)();

} // namespace core

// 每个插件导出这一个 C++ 函数即可
// extern CORE_API std::unique_ptr<core::IPlugin> core_create_plugin();
```

**对比前一版**：不再有 `const char* const* dependencies` 这种 C 风格写法，直接用 `std::vector<std::string>`。

### 2.3 自定义结构体可以直接用

```cpp
// include/core/types.h —— 这些类型现在是"正常"的 C++ 结构体
namespace core {

struct Endpoint {
  std::string host;
  uint16_t port = 0;
  std::string scheme;

  std::string url() const {
    return scheme + "://" + host + ":" + std::to_string(port);
  }
};

struct Result {
  bool ok = false;
  std::string message;
  std::vector<std::byte> payload;
};

} // namespace core
```

这些结构体可以直接作为接口参数/返回值跨 DLL 传递，不需要拆成 `const char* + size`。

---

## 3. 两种链接模式（按你的实际情况选）

### 模式 A：静态链接 + 自注册（最简单，推荐）

如果所有插件都在同一次构建中产出，最干净的做法是**编译期自注册**，连工厂导出都省了。

```cpp
// include/core/plugin.h 末尾
#define CORE_REGISTER_PLUGIN(ClassName, Name, Version)                    \
  namespace {                                                             \
  const bool ClassName##_registered = [] {                                \
    core::PluginRegistry::instance().registerFactory(                     \
      Name, Version, []() -> std::unique_ptr<core::IPlugin> {              \
        return std::make_unique<ClassName>();                              \
      });                                                                 \
    return true;                                                           \
  }();                                                                     \
  }
```

插件实现文件：

```cpp
#include <core/plugin.h>
#include <core/service_registry.h>

class NetworkPlugin final : public core::IPlugin {
  core::PluginInfo info_{"network", "1.0.0", {"core.logger"}, kApiVersion};
public:
  const core::PluginInfo& info() const override { return info_; }
  bool initialize(core::ServiceRegistry& reg) override {
    auto* log = reg.acquire<core::ILogger>("core.logger");
    if (!log) return false;
    log->info("network plugin ready");
    return true;
  }
  void shutdown() override { /* ... */ }
};

CORE_REGISTER_PLUGIN(NetworkPlugin, "network", "1.0.0")
```

**优点**：零手动装配、无动态加载失败、启动时全部就绪。
**缺点**：所有插件都进同一个二进制，体积大；不能运行时按需加载。

### 模式 B：动态库 + C++ 工厂（保留按需加载）

如果仍然要 `.dll`/`.so` 形态（按需装载、独立升级），用 C++ 工厂函数：

```cpp
// 插件侧
extern "CORE_API" std::unique_ptr<core::IPlugin> core_create_plugin() {
  return std::make_unique<NetworkPlugin>();
}
```

加载侧：

```cpp
using Factory = std::unique_ptr<core::IPlugin> (*)();
auto handle = loadLibrary("plugins/network.dll");
auto factory = reinterpret_cast<Factory>(getSymbol(handle, "core_create_plugin"));
auto plugin = factory();   // unique_ptr 直接跨边界接管，同 CRT 安全
```

**注意**：Windows 上导出的 C++ 函数返回 `std::unique_ptr` 时，DLL 和 EXE 必须链接**同一个 CRT DLL**（都是 `/MD` 或都是 `/MDd`），不能 Debug/Release 混用。

---

## 4. 服务注册表（C++ 原生版）

```cpp
// include/core/service_registry.h
class CORE_API ServiceRegistry {
public:
  template <class Interface>
  Interface* acquire(const std::string& name) {
    auto it = services_.find(name);
    return it == services_.end() ? nullptr : static_cast<Interface*>(it->second.get());
  }

  template <class Interface, class Impl>
  void registerService(const std::string& name, std::unique_ptr<Impl> impl) {
    services_[name] = std::move(impl);   // core 接管所有权
  }

  void releaseService(const std::string& name) { services_.erase(name); }

private:
  std::unordered_map<std::string, std::unique_ptr<void, void(*)(void*)>> services_;
};
```

**改进点**：用 `unique_ptr` 管理生命周期，core 统一持有，插件退出时不需要手动 delete——这比前一版的引用计数简单得多。

如果服务需要引用计数（多个插件共享），换成 `std::shared_ptr<void>` 即可，且同 CRT 下完全安全。

---

## 5. 异常策略（现在可以直接用）

同 CRT 下，异常可以跨 DLL 边界传播：

```cpp
// core 侧统一兜底
try {
  plugin->initialize(registry);
} catch (const core::PluginError& e) {
  log->error("plugin {} init failed: {}", plugin->info().name, e.what());
} catch (const std::exception& e) {
  log->error("unexpected error: {}", e.what());
}
```

**仍建议**：在线程入口处 catch 所有异常，不要让异常逃出线程函数（会导致 `std::terminate`）——这与 ABI 无关，是 C++ 线程的基本规则。

---

## 6. 头文件分层（仍然保留）

```
include/core/        ← 插件可引用：接口、稳定类型、导出宏
core/internal/       ← 仅 core 内部：具体实现细节
plugins/xxx/include/ ← 插件公开头（若被其他插件依赖）
```

CMake 强制边界的方式不变：

```cmake
target_include_directories(core
  PUBLIC  include/
  PRIVATE core/internal/
)
```

**为什么同构建还要分层**：不是为了 ABI，而是为了**编译时间**和**防止内部细节扩散**。插件 include 一个 core 内部头，core 一改就要重编译所有插件。

---

## 7. 简化后的反模式

| 反模式 | 为什么还是不行 |
|---|---|
| core `#include` 插件头 | 依赖反转，与 ABI 无关，架构直接崩 |
| 插件间直接 `#include` 彼此头 | 依赖网失控，加载顺序无解 |
| 在公开头里放实现细节 | 编译防火墙失效，改一处全量重编 |
| 动态库 Debug/Release 混链 | 唯一仍然危险的 ABI 问题：CRT 不一致 |
| 异常逃出线程入口 | `std::terminate`，与 ABI 无关 |
| `initialize` 里调用未初始化插件 | 生命周期问题，与 ABI 无关 |

---

## 8. 落地建议

```
同一次构建、全是自己的代码 → 优先选模式 A（静态 + 自注册）
   ↓ 简单、零装配、编译期发现错误
确实需要按需加载/独立升级 → 选模式 B（动态库 + C++ 工厂）
   ↓ 统一 /MD 或 /MDd，不要混用
无论哪种 → 保留头文件分层 + 服务注册表 + 生命周期管理
```

**最简起点**：
1. `core_api.h`（导出宏 + 版本常量）
2. `plugin.h`（`IPlugin` + `PluginInfo` + `CORE_REGISTER_PLUGIN` 宏）
3. `service_registry.h`（`unique_ptr` 持有服务）
4. 一个示例插件 + 一个示例服务
5. 跑通后再逐步把功能搬进插件

---

*本文是《插件化大一统架构设计》的简化版，适用于同构建、同编译器、全自有代码的场景。前一版文档中的 ABI 红线在此场景下不再适用，但架构纪律仍然保留。*
