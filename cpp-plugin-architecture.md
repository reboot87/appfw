# 插件化大一统架构设计：core.dll + 按需插件

> 目标：核心最小化（只放"没有它跑不起来"的能力），其余能力做成插件，需要什么装什么。
> 重点回答：**core.dll 放什么、插件放什么、插件该引用哪些头文件、跨 DLL 边界怎么传数据**。

---

## 0. 架构原则（四条铁律）

1. **依赖单向**：插件 → core，**core 绝不反向依赖任何插件**。core 只认识接口，不认识实现。
2. **接口在 core，实现可插拔**：core 定义 `ILogger`、`IConfig`、`IEventBus` 等接口；实现可以是 core 内置的，也可以是插件提供的——这就是"类似 Qt 的意义"。
3. **头文件分层公开**：插件只能 `#include <core/...>` 下的稳定头文件；core 内部头文件不对外暴露。
4. **跨 DLL 边界只传稳定类型**：不传 STL 容器、不传自定义类对象、不跨边界分配/释放内存。

---

## 1. core.dll 放什么 / 插件放什么

### 1.1 core.dll（最小内核，缺它跑不起来）

| 能力 | 为什么必须在 core |
|---|---|
| 基础类型与导出宏 | 所有插件都要用，必须唯一来源 |
| 插件管理器 | 加载、卸载、生命周期调度 |
| 服务注册表 | 插件之间解耦通信的中枢 |
| 事件总线 | 发布订阅，插件间零直接依赖 |
| 对象生命周期 / allocator | 统一内存策略，避免跨 DLL 释放 |
| 日志、配置、错误处理 | 所有模块都要用，且必须在插件加载前就绪 |
| 定时器 / 任务调度 | 基础设施，插件普遍依赖 |
| IO 抽象 | 统一文件、路径、流 |

**判断标准**：如果某个能力被 3 个以上插件依赖，且它本身没有业务含义，就该进 core。

### 1.2 插件（按需装载）

- UI 组件与视图
- 网络协议实现（HTTP/MQTT/自定义协议）
- 序列化格式（JSON/Protobuf/FlatBuffers 适配器）
- 业务功能模块
- **第三方库集成**——这是隔离第三方库的最佳位置，避免污染 core 的依赖和 ABI
- 平台特定实现（Windows/Linux/macOS 各自一个插件）

**粒度建议**：按"可独立启用/禁用的能力域"划分，不要按类划分。太细会导致插件间依赖爆炸，太粗则失去按需的意义。

---

## 2. 头文件分层：插件该引用什么（核心问题）

### 2.1 目录结构

```
project/
├── include/                      # 唯一对外暴露的头文件根
│   └── core/                     # 插件唯一可引用的目录
│       ├── core_api.h            # 导出宏、版本宏、基础类型
│       ├── types.h               # Span、StringView 等稳定类型
│       ├── plugin.h              # IPlugin 接口 + 插件描述
│       ├── service_registry.h    # 服务注册/查询
│       ├── event_bus.h           # 事件总线
│       ├── logger.h              # ILogger 接口
│       ├── config.h              # IConfig 接口
│       └── error.h               # 错误类型
├── core/
│   ├── src/                      # core 实现（.cpp 不对外）
│   └── internal/                 # core 内部头文件，插件不可见
│       ├── plugin_loader_p.h
│       └── service_registry_p.h
├── plugins/
│   ├── network/
│   │   ├── include/network/      # 该插件的公开头（仅当被其他插件依赖）
│   │   └── src/
│   └── ui/
└── CMakeLists.txt
```

### 2.2 引用规则（写进项目约定）

```cpp
// 插件代码里——正确
#include <core/core_api.h>
#include <core/plugin.h>
#include <core/service_registry.h>

// 插件代码里——禁止
#include "../../core/internal/plugin_loader_p.h"   // 内部头
#include "core/src/xxx.h"                            // 跨层引用
```

**实现手段**：在 CMake 里，core target 用 `PUBLIC` 只包含 `include/`，`internal/` 用 `PRIVATE`：

```cmake
add_library(core SHARED ${CORE_SOURCES})
target_include_directories(core
  PUBLIC  $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/include>
  PRIVATE ${CMAKE_SOURCE_DIR}/core/internal
)
target_compile_definitions(core PRIVATE CORE_BUILDING)

# 插件自动继承 core 的 PUBLIC include 路径，且看不到 internal
add_library(plugin_network SHARED ${NETWORK_SOURCES})
target_link_libraries(plugin_network PRIVATE core)
```

**不要复制头文件**——通过 include 路径共享，保证唯一版本。

### 2.3 稳定头文件的内容纪律

`include/core/` 下的头文件：

- 只声明接口、稳定类型、导出宏
- **不放**任何内部类的定义
- **不放**STL 容器作为接口签名（用自定义 `Span` / `StringView` 替代）
- 用 Pimpl 隔离实现变化（接口类只有纯虚函数和虚析构）
- 每个头文件都要能独立编译通过（自包含）

---

## 3. 插件接口设计

### 3.1 导出宏（`core_api.h`）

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

#define CORE_API_VERSION 1

namespace core {

// 稳定的视图类型：不拥有内存，可跨 DLL 传递
template <class T>
struct Span {
  const T* data;
  size_t size;
  const T* begin() const { return data; }
  const T* end() const { return data + size; }
};

struct StringView {
  const char* data;
  size_t size;
};

} // namespace core
```

### 3.2 插件接口（`plugin.h`）

```cpp
#pragma once
#include <core/core_api.h>

namespace core {

class ServiceRegistry;

struct PluginInfo {
  const char* name;
  int api_version;        // 该插件需要的 core API 版本
  const char* version;    // 插件自身版本
  const char* const* dependencies; // 依赖的其他插件名，nullptr 结尾
};

class CORE_API IPlugin {
public:
  virtual ~IPlugin() = default;
  virtual const PluginInfo& info() const = 0;
  virtual bool initialize(ServiceRegistry& registry) = 0;
  virtual void shutdown() = 0;
};

} // namespace core

// 每个插件必须导出的唯一入口：extern "C" 稳定 ABI
extern "C" CORE_API core::IPlugin* core_create_plugin();
extern "C" CORE_API void core_destroy_plugin(core::IPlugin* p);
```

**为什么不直接导出 C++ 类**：用 `extern "C"` 函数返回接口指针，可以避免 C++ 名字修饰和 RTTI 跨 DLL 的问题，同时保留 C++ 接口的表达力。这是 Qt 插件和 COM 的共同思路。

### 3.3 插件实现示例

```cpp
#include <core/plugin.h>
#include <core/service_registry.h>
#include <core/logger.h>

namespace {
class NetworkPlugin final : public core::IPlugin {
  core::PluginInfo info_{"network", CORE_API_VERSION, "1.0.0", nullptr};
  core::ILogger* logger_ = nullptr;
public:
  const core::PluginInfo& info() const override { return info_; }

  bool initialize(core::ServiceRegistry& reg) override {
    // 从 core 取服务，不直接依赖任何具体实现
    logger_ = reg.acquire<core::ILogger>("core.logger");
    if (!logger_) return false;
    logger_->info("network plugin initialized");
    // 注册自己提供的服务
    reg.registerService("plugin.http_client", &http_client_);
    return true;
  }
  void shutdown() override {
    reg_release();
  }
};
} // namespace

extern "C" CORE_API core::IPlugin* core_create_plugin() {
  return new NetworkPlugin();
}
extern "C" CORE_API void core_destroy_plugin(core::IPlugin* p) {
  delete p;  // 注意：必须与创建方同一个 CRT
}
```

---

## 4. 服务注册表："需要什么就放什么插件"的实现

```cpp
// include/core/service_registry.h
class CORE_API ServiceRegistry {
public:
  template <class Interface>
  Interface* acquire(const char* name);

  template <class Interface>
  void registerService(const char* name, Interface* impl);

  template <class Interface>
  void releaseService(const char* name);
};
```

**关键设计**：

- 插件**只依赖接口**（头文件来自 core），不依赖提供服务的那个插件
- 谁提供服务在运行时决定——core 内置的 logger 可以被插件提供的高级 logger 替换，其他插件无感
- 服务有引用计数，插件卸载时释放服务，core 保证服务在所有使用者释放后才销毁

**通信路径优先级**：
1. 同步调用 → 服务注册表（拿到接口直接调）
2. 异步通知 → 事件总线（发布订阅，完全解耦）
3. 插件间禁止 `#include` 其他插件的头文件（除非显式声明为依赖，且通过 CMake target 传递）

---

## 5. 插件加载与生命周期

```
扫描插件目录
   ↓
读取元数据（名称/版本/API 版本/依赖）
   ↓
版本协商（api_version 不匹配 → 拒绝加载并记录原因）
   ↓
拓扑排序（按 dependencies 决定加载顺序）
   ↓
dlopen / LoadLibrary
   ↓
调用 core_create_plugin()
   ↓
initialize(registry)  ← 服务注册、事件订阅
   ↓
运行中：通过服务/事件协作
   ↓
shutdown()  ← 释放服务、退订事件、停线程
   ↓
core_destroy_plugin()
   ↓
dlclose / FreeLibrary
```

**每个阶段能做什么要写清楚**：

| 阶段 | 允许 | 禁止 |
|---|---|---|
| `initialize` | 注册服务、订阅事件、创建资源 | 调用其他未初始化插件的服务 |
| 运行中 | 正常使用服务 | 直接 `delete` 别人的对象 |
| `shutdown` | 释放服务、退订、停线程 | 抛出跨 DLL 的异常 |

**热卸载**的前提：所有资源在 `shutdown` 里释放干净，且没有线程还在这个插件的代码里跑——这是最容易出问题的地方，建议先不做热卸载，只做"重启生效"。

---

## 6. ABI 边界规则（什么能传、什么不能传）

| 类型 | 能否跨 DLL | 说明 |
|---|---|---|
| 基础类型 `int`/`double`/`bool` | ✅ | 安全 |
| `const char*` + 长度 | ✅ | 调用方保证生命周期 |
| 自定义 `Span`/`StringView` | ✅ | 不拥有内存，安全 |
| 接口指针（纯虚类） | ✅ | 虚函数调用跨 DLL 安全 |
| `std::string` / `std::vector` | ❌ | 不同 CRT 的堆不兼容，析构会崩 |
| C++ 异常 | ❌ | 不要跨 DLL 边界传播 |
| STL 迭代器 / lambda | ❌ | ABI 不稳定 |
| 自定义类对象（按值） | ❌ | 布局随编译器变化 |

**内存规则**：谁分配谁释放。core 提供的接口如果需要返回数据，用 core 的 allocator 分配，并提供配套的释放函数。

---

## 7. 版本协商与依赖

```cpp
// 插件声明
static core::PluginInfo info_{
  "network",
  CORE_API_VERSION,      // 需要 core API 版本
  "1.2.0",
  nullptr
};
```

core 加载时检查：
- `info.api_version > CORE_API_VERSION` → 拒绝（插件需要更新的 core）
- `info.api_version < CORE_API_VERSION` → 可加载（向后兼容），或按策略拒绝
- 依赖的插件不存在 → 拒绝并给出明确日志

**API 版本管理纪律**：
- 新增接口、新增虚函数（加在末尾）→ 小版本递增，保持兼容
- 删除/修改现有虚函数签名 → 大版本递增，破坏兼容
- 永远不要在中间插入虚函数（会改变虚表顺序）

---

## 8. 与 Qt 模式的对应关系

| Qt 概念 | 本方案对应 |
|---|---|
| `QCoreApplication` | core.dll 的运行时 |
| `QPluginLoader` | 插件管理器 |
| 纯虚接口 + `Q_DECLARE_INTERFACE` | `IPlugin` + 服务注册表 |
| moc 元对象 / 信号槽 | 事件总线（发布订阅） |
| Qt 核心模块 vs 插件模块 | core.dll vs 插件 DLL |
| PyQt/PySide 绑定 | core 的 C API 边界（供其他语言接入） |

Qt 用 moc 生成元对象信息来做运行时类型识别；本方案用 `PluginInfo` 元数据 + 服务名字符串达到同样目的，但更轻量、不依赖代码生成工具。

---

## 9. 反模式（避坑清单）

1. **core 里 `#include` 插件头文件** —— 依赖反转，架构立即崩塌
2. **接口里用 `std::string` 做参数** —— 跨 CRT 崩溃，且难查
3. **插件之间直接动态库加载** —— 依赖网失控，加载顺序无解
4. **没有版本检查就加载** —— ABI 不匹配导致随机崩溃
5. **异常跨 DLL 传播** —— 不同编译器的异常模型不兼容
6. **热卸载不做引用计数** —— 卸载后指针悬垂
7. **把第三方库静态链进 core** —— 污染 core ABI，且版本冲突
8. **插件粒度按类划分** —— 插件数量爆炸，管理成本超过收益

---

## 10. 落地顺序建议

```
第 1 步：定义 core_api.h（导出宏 + 稳定类型）+ plugin.h（IPlugin）
第 2 步：实现服务注册表 + 事件总线（core 的核心价值所在）
第 3 步：实现插件管理器（加载 + 版本检查 + 生命周期）
第 4 步：把日志/配置做成 core 内置服务，跑通第一个插件
第 5 步：逐步把现有功能搬进插件，每搬一个验证一次
第 6 步：最后才考虑热卸载和多语言绑定
```

**先做出一个最小闭环**（core + 1 个插件 + 1 个服务），比设计完美但迟迟不落地重要得多。

---

*本文与前四份文档配套：规范定底线、技术给手法、技能图谱补能力域、项目清单查漏，本文定架构。*
