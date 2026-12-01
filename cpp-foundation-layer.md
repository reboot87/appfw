# 日志、配置应该是独立基础库，不是插件

> **后续更新**：本文的“独立基础库”判断仍然成立，但全局函数 API 已被用户进一步修正为依赖注入。最终方案见 [`cpp-logging-dependency-injection.md`](cpp-logging-dependency-injection.md)。

> 用户判断：日志、配置这种非常基础的功能应该完全独立，不该放在插件里。
> 结论：**这个判断是对的**，前提是它们不需要运行时替换/裁剪。我上一版把日志做成插件是过度设计。

---

## 0. 先承认：我上一版错在哪

我上一版把日志做成基础服务插件，隐含了三个假设：

1. 日志实现需要被替换（开发期 stdout，生产期写文件/上报）
2. 不同部署需要裁剪日志能力
3. core 不能依赖任何第三方库

**如果你的实际情况是"日志永远用同一套实现、永远存在、不可裁剪"**，那这三个假设都不成立。为插件化付出的代价——`setSink` 注入、启动期缓冲、两阶段加载、`ILogSink` + `ILogger` 双接口——全是多余的复杂度。

**插件的本质是"可装卸、可替换、可裁剪的能力"**。日志/配置如果是"永远存在、所有人依赖、不可裁剪的设施"，就不该是插件。

---

## 1. 关键澄清："独立"有两种，别混淆

用户说"独立于插件的功能"，这有两种实现，差别很大：

| 做法 | 说明 | 问题 |
|---|---|---|
| ❌ 放进 core.dll | core 直接包含日志实现 | core 会被第三方库污染，违反"core 只装机制" |
| ✅ **独立 Foundation 基础库** | 日志/配置作为独立库，core 和插件都链接它 | **这才是正解** |

**"独立"≠"塞进 core"**，而是**单独一层，在 core 之下**。

---

## 2. 修正后的三层架构

```
┌──────────────────────────────────────────────┐
│ 插件层：可装卸的业务/能力                    │
│   auth · reporting · network · ui · ...      │
│   （链接 foundation + core）                 │
├──────────────────────────────────────────────┤
│ core.dll：插件系统本身的机制                 │
│   插件管理器 · 服务注册表 · 事件总线         │
│   （链接 foundation）                        │
├──────────────────────────────────────────────┤
│ foundation 基础库：永远存在的设施            │
│   日志 · 配置 · 字符串 · 容器 · 错误类型      │
│   （独立库，不参与插件生命周期）              │
└──────────────────────────────────────────────┘
```

**依赖方向**：插件 → core → foundation，同时插件 → foundation（直接用日志/配置）。

**关键变化**：日志/配置**不在服务注册表里**，core 和插件直接调用 foundation 的 API。

---

## 3. 为什么这样更好

| 上一版（插件化日志） | 这一版（Foundation 库） |
|---|---|
| 需要 `setSink` 注入 | 直接调用 `log::error(...)` |
| 需要启动期缓冲 + flush | 没有鸡生蛋问题，无需缓冲 |
| 需要两阶段加载 | 加载顺序不再受日志约束 |
| 需要 `ILogSink` + `ILogger` 双接口 | 一套简单 API |
| 日志插件加载失败要兜底 | 日志永远可用（它就是基础库） |
| 6 个文件 + 一堆机制 | 2~3 个文件，直接了当 |

**复杂度大幅下降，而且更符合"日志是基础设施"的直觉。**

---

## 4. Foundation 层的两个设计要点

### 4.1 做成动态库还是静态库？

| 方案 | 问题 |
|---|---|
| 静态库分别链进 core.dll 和每个插件.dll | ⚠️ **全局状态分裂**——日志级别、sink 列表在每个 DLL 里各有一份，改配置不生效 |
| **独立 foundation.dll**（推荐） | 所有模块共享一份全局状态，配置一次生效 |

**结论**：如果日志/配置有全局状态（日志级别、配置缓存），做成**独立的 foundation.dll**，让 core 和所有插件都链接它，保证状态唯一。

### 4.2 API 设计：不要学插件的接口抽象

Foundation 是编译期依赖，不需要虚接口：

```cpp
// foundation/include/foundation/log.h —— 简单直接的函数 API
namespace foundation::log {
  void debug(std::string_view msg);
  void info(std::string_view msg);
  void warn(std::string_view msg);
  void error(std::string_view msg);
  void setLevel(Level level);
}

// 调用方——core 里直接用，插件里也直接用
foundation::log::error("plugin initialize failed: " + name);
```

不需要 `ILogger`、不需要 `acquire<ILogger>()`、不需要 `setSink()`。**它是链接期依赖，不是运行时服务。**

配置同理：

```cpp
namespace foundation::config {
  std::string getString(std::string_view key, std::string_view default_value);
  int getInt(std::string_view key, int default_value);
  void reload();   // 可选：热更新
}
```

---

## 5. 那什么时候日志才需要做成插件？

只有当出现以下**真实需求**时，才值得插件化：

| 需求 | 说明 |
|---|---|
| **运行时替换实现** | 客户 A 用 syslog，客户 B 用自定义日志系统，同一份二进制 |
| **按需裁剪** | 某些部署完全不要日志（嵌入式、极小安装包） |
| **第三方隔离** | 日志库许可证特殊，或版本冲突严重，必须隔离 |

**没有这些需求 → 基础库。有其中一条 → 才考虑插件化。**

同样道理适用于：配置、序列化、加密、压缩、字符串工具、容器工具。

---

## 6. 服务注册表还留着干什么？

留着给**真正的服务**——那些"运行时才确定由谁提供、可能被替换、有业务语义"的东西：

- `IAuthService`（认证实现可能换）
- `IStorageBackend`（存储后端可能换）
- 插件之间暴露的可替换能力

**判断标准**：如果这个东西"编译时就能确定唯一实现" → Foundation 库；"运行时才确定实现" → 服务注册表。

---

## 7. 脚手架调整

基于这个修正，脚手架会做以下调整：

| 删除 | 新增 |
|---|---|
| `include/core/logging.h`（ILogSink + CoreLog） | `foundation/include/foundation/log.h` |
| `include/core/logger.h`（ILogger） | `foundation/include/foundation/config.h` |
| `core/src/logging.cpp`（注入机制） | `foundation/src/log.cpp`、`config.cpp` |
| `plugins/logging/`（日志插件） | `foundation/CMakeLists.txt`（独立 DLL） |
| `tests/test_core_logging.cpp`（注入测试） | `tests/test_foundation.cpp`（API 测试） |

`application.cpp` 不再需要两阶段加载，日志直接调用 `foundation::log::*`。

---

## 8. 一句话总结

> **日志、配置是编译期的链接依赖（Foundation 层），不是运行时的可插拔服务（插件层）。
> 如果它们永远存在、唯一实现、不可裁剪，就该完全独立成基础库——core 和插件都直接用，不走服务注册表。**

---

*本文修正了《core 需要日志但日志在插件里》一文的方案：在"日志不可替换/不可裁剪"的前提下，Foundation 基础库是更简洁的正解。*
