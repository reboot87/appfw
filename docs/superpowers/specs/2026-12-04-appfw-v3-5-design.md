# appfw V3-5 设计：插件生命周期退出链路加固

> 状态：**待确认**（规格先提交，批准后再实现；本文件不改动任何代码）
> 版本：V3-5
> 前置：V3-4 已合入（CLI 子命令、插件依赖拓扑排序、外部清单 + 能力协议、逆序 shutdown）

## 1. 背景与缺口

`cpp-plugin-architecture.md` 规定的完整插件生命周期为：

```
扫描 → 元数据 → 版本协商 → 拓扑排序 → dlopen → create → initialize → 运行 → shutdown → destroy → dlclose
```

V3-4 闭合了前半段（扫描/清单/版本协商/拓扑排序/能力校验）和 `shutdown` 的逆序调用，但退出链路仍有四处缺口：

| # | 缺口 | 证据 |
|---|------|------|
| G1 | **「运行中」阶段是空操作** | `Application::runLifecycle` 在 `publish("app.ready")` 后立即进入 shutdown 并退出（`core/src/application.cpp`），没有「运行 → 收到停止信号 → 优雅退出」的真实路径 |
| G2 | **无信号处理** | `core/src/main.cpp` 只装了崩溃处理器，没有 SIGINT/SIGTERM/CTRL-C 的优雅停止钩子；进程只能随 `run` 自然结束 |
| G3 | **`IPlugin` 无显式 `destroy()` 阶段** | 架构文档规定 `shutdown → destroy → dlclose`，当前 `IPlugin` 只有 `initialize/shutdown`（`foundation/include/foundation/plugin.h`），最终资源释放全压在 `shutdown()` + 析构，缺一个对称的显式最终化钩子 |
| G4 | **全链路未在 sanitizer 下回归验证** | 项目记忆中有大量析构时序 / 跨 DLL 析构的硬约束（`project_memory.md` L13-44），当前靠人工保证；`-DENABLE_ASAN=ON` 已可用（`cmake/Sanitizers.cmake`）但退出链路没有 ASan/leak 回归 |

## 2. 目标

1. 给 `IPlugin` 增加显式 `destroy()` 阶段，让生命周期对称：`initialize → (运行) → shutdown → destroy`。
2. 提供进程内优雅停止机制 `requestStop()`/`isStopRequested()`，并安装平台信号处理（POSIX `SIGINT`/`SIGTERM`，Windows `CTRL_C_EVENT`/`CTRL_CLOSE_EVENT`）把信号转为停止请求。
3. `run` 子命令支持 `--foreground`：初始化后阻塞运行，直到收到停止请求再走完整 shutdown → destroy → 卸载链路，使「运行中」阶段真实存在。
4. 在 ASan 下验证完整 `load → init → run → stop → shutdown → destroy → unload` 链路无泄漏 / 无 UAF / 无跨 DLL 析构问题，形成回归。

## 3. 非目标（范围冻结，V3-5 不做）

- **不做运行时热重载 / 插件卸载公开 API**：项目硬约束（`project_memory.md` L45）明确「暂不提供运行时卸载/热重载公开 API」，架构文档也把热卸载排在最后一步。V3-5 的 `destroy`/`unload` 仍只在进程退出（或 `run` 结束）时触发一次。
- **不做跨进程 `app stop`**：停止 = 本进程信号或本进程内 `requestStop()` 调用；不引入 pidfile/socket 等 IPC 去停另一个实例。
- **不引入新第三方依赖**。
- **不闭合 V3-4 的清单限制**（schema 演进、一 DLL 多插件清单）—— 属另一主题。
- **不接 Crashpad** —— 属另一主题。

## 4. 设计

### 4.1 `IPlugin::destroy()` 阶段 + ABI 版本递增

**改动**（`foundation/include/foundation/plugin.h`）：

```cpp
class IPlugin {
public:
  virtual ~IPlugin() = default;
  virtual const PluginInfo& info() const = 0;
  virtual bool initialize(const PluginContext& ctx) = 0;
  virtual void shutdown() = 0;
  virtual void destroy() {}   // 新增：非纯虚，默认空实现，放在 vtable 末尾
};
```

**语义约定**（写入 `plugin.h` 注释）：
- `initialize()`：注册能力、订阅事件、启动线程、申请资源。
- `shutdown()`：停止线程、退订事件、归还服务；**可被调用多次**（初始化失败的回滚路径已调用一次），实现必须幂等。
- `destroy()`：在 `shutdown()` 之后、对象析构之前调用的最终不可逆清理；释放任何 `shutdown` 未释放的插件持有资源。宿主保证每个成功 `create` 的插件都恰好调用一次 `destroy()`（即使 `initialize` 失败，也先 `shutdown` 再 `destroy`）。

**ABI 影响**：给 `IPlugin` 增加虚函数会改变 vtable 布局 → 对旧插件 DLL 是 ABI 破坏。因此：

- `kPluginApiVersion` 从 `1` 递增到 `2`（`foundation/include/foundation/plugin.h`）。
- V3-4 的版本协商已经会拒绝 `manifest.api_version != host` 的插件；仓库内所有插件（`plugins/network`、测试用 `alpha`/`beta`）的清单 `api_version` 同步更新为 `2`，并随宿主一起重编译。
- 外部若残留 v1 预编译插件 DLL，加载时会被明确拒绝（`api_version mismatch`），不会产生 UB。这正是 V3-4 版本协商机制的设计用途。

**宿主调用顺序**（`core/src/application.cpp`，`runLifecycle` Phase 6 之后）：

```
for p in reverse(plugins_):  p->shutdown();
for p in reverse(plugins_):  p->destroy();     // 新增：逆序 destroy
plugins_.clear();             // 析构（vector 逆序销毁，与 reverse 一致）
// 随后 loader_ 析构：removeFactories + 逆序 FreeLibrary
```

初始化失败的插件同样走 `shutdown()` → `destroy()` 后再丢弃（与现有失败回滚路径一致，只是补一次 `destroy`）。

### 4.2 优雅停止：`requestStop()` + 信号处理

**新增公共 API**（`core`，新头 `include/core/stop_token.h` 或放入 `application.h`）：

```cpp
namespace appfw {
CORE_API void requestStop();          // 线程安全、异步信号安全：只写一个 atomic
CORE_API bool isStopRequested();      // 线程安全读
CORE_API bool installStopSignalHandler();  // 幂等；安装平台信号/控制台处理器
}
```

实现要点（`core/src/stop_token.cpp`）：
- 一个进程级 `std::atomic<bool> g_stop{false}`。
- `requestStop()` 仅做 `g_stop.store(true, std::memory_order_release)` —— **异步信号安全**（不分配、不锁、不记日志）。
- POSIX：`signal(SIGINT, handler)` / `signal(SIGTERM, handler)`，handler 调用 `requestStop()`。
- Windows：`SetConsoleCtrlHandler` 处理 `CTRL_C_EVENT` 和 `CTRL_CLOSE_EVENT`，回调调用 `requestStop()`。
- `installStopSignalHandler()` 用 `std::once_flag` 保证只装一次；重复调用安全返回。

**信号安全纪律**（写入实现注释，呼应项目硬约束）：handler 内禁止使用 logger、`std::mutex`、动态分配；只允许原子写。所有日志输出在主循环里基于 `isStopRequested()` 完成。

### 4.3 `run --foreground`：让「运行中」真实存在

`Application::runLifecycle`（`core/src/application.cpp`）在 `publish("app.ready")` + `EventBus::flush()` 之后，根据是否前台运行决定：

```cpp
if (foreground) {
  logger.info("running, waiting for stop signal (Ctrl-C / SIGTERM) ...");
  while (!isStopRequested()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));  // 轮询，简单便携
  }
  logger.info("stop requested, shutting down ...");
}
// 否则维持现有行为：直接进入 shutdown（向后兼容）
```

- **默认行为不变**：`app run` / `app.exe` 无参数 = 立即初始化后 shutdown 退出（V3-4 冒烟测试预期不变）。
- `app run --foreground`（或 `-f`）= 阻塞运行直到停止请求。
- 停止来源：信号（SIGINT/SIGTERM/CTRL-C）或进程内 `requestStop()`（供测试调用）。
- 轮询间隔 50ms：停止延迟可接受，且避免从信号 handler 调 `condition_variable::notify`（非异步信号安全）。后续若需要更低延迟可换自管道/事件对象，V3-5 不做。

`foreground` 的判定：CLI 标志 `--foreground`/`-f` 优先；无标志时读配置 `app.foreground`（bool，默认 false）。`runApplication` 把该布尔值透传给 `Application`。

### 4.4 卸载顺序保证

当前 `PluginLoader`（析构）已按 `handles_.rbegin()` 逆序 `FreeLibrary`，且成员声明顺序保证 `plugins_`（含所有 `IPlugin` 实例）先于 `loader_` 析构 —— 即所有插件对象析构完成后才卸载 DLL，避免跨 DLL vtable 悬空。V3-5 在此基础上：

- 显式 `destroy()` 逆序调用发生在 `plugins_.clear()` **之前**，确保 `destroy()` 执行时 DLL 仍在内存中。
- 保持 `plugins_.clear()` → `loader_` 析构的现有顺序不变（已正确）。
- ASan 测试专门验证此顺序下无 UAF / 无泄漏。

## 5. 文件改动清单（仅规划，批准后实施）

| 文件 | 改动 |
|------|------|
| `foundation/include/foundation/plugin.h` | `IPlugin` 增加 `virtual void destroy() {}`；`kPluginApiVersion` 1→2 |
| `foundation/src/plugin_manager.cpp` | 无功能改动（`destroy` 由宿主调用，registry 不感知） |
| `include/core/stop_token.h`（新） | 声明 `requestStop` / `isStopRequested` / `installStopSignalHandler` |
| `core/src/stop_token.cpp`（新） | 实现：atomic 标志 + POSIX/Windows 信号处理（平台 `#ifdef`） |
| `include/core/application.h` | `runApplication` 透传 `foreground` 标志；或新增 `Application` 构造参数 |
| `core/src/application.cpp` | Phase 6 后加逆序 `destroy()`；`app.ready` 后加 `--foreground` 阻塞等待 |
| `core/src/main.cpp` | 启动时调用 `installStopSignalHandler()` |
| `core/CMakeLists.txt`（或根） | 注册 `core/src/stop_token.cpp` |
| `plugins/network/network_plugin.json` | `api_version` 1→2 |
| `plugins/network/network_plugin.cpp` | 如需要可实现 `destroy()`（默认空即可，可选） |
| `tests/` 假插件清单（alpha/beta） | `api_version` 1→2 |
| `README.md` | 文档：`destroy()` 语义、`--foreground`、停止信号 |

## 6. 测试计划

| 测试 | 链接 | 验证点 |
|------|------|--------|
| `test_plugin_destroy.cpp`（新） | core | 假插件记录 `initialize/shutdown/destroy` 调用顺序到文件；跑 `--foreground` + `requestStop()`，断言调用顺序正确、`destroy` 在 `shutdown` 之后且每个插件恰好一次 |
| `test_stop_token.cpp`（新） | core | `requestStop`/`isStopRequested` 语义；`installStopSignalHandler` 幂等（重复调用不崩、不重复注册） |
| 扩展 `test_plugin_load_order` 集成测试 | core | alpha/beta 增加 `destroy` 记录，断言逆序 destroy（beta 先于 alpha）且在 shutdown 之后 |
| **ASan 回归** | — | `cmake -B build-asan -DENABLE_ASAN=ON` 构建；一个专用假插件在 `initialize` 分配、`destroy` 释放（故意在 `shutdown` 不释放），跑完整生命周期，`ASAN_OPTIONS=detect_leaks=1` 下断言无泄漏、无 UAF。MinGW 若 ASan leak 检测不可用则至少保证无 ASan 报错；leak 断言在 CI ubuntu sanitizer job 上跑（`project_memory.md` L18） |

新测试需通过 3 轮零 flaky（V3-3/V3-4 标准）。全部 277+ 现有测试不得回归。

## 7. Stub 构建约束

- `destroy()`：纯虚函数默认实现 → 始终编译。
- `stop_token`：`std::atomic` + 平台 `#ifdef`（`<signal.h>` / `windows.h`）→ 所有平台编译。
- `--foreground`：纯标准库 → 始终编译。
- stub（`APPFW_USE_NLOHMANN=OFF` 等全关）下 `parsePluginManifest` 仍返回错误，但 `destroy`/`stop`/`foreground` 与清单无关，不受影响。`app run --foreground` 在 stub 下仍可阻塞运行（无插件或无清单插件）。

## 8. 验收标准

1. `build-all` 全绿（含新增测试），`-Wall -Wextra -Wpedantic -Werror` 零告警。
2. `app run`（无 `--foreground`）行为与 V3-4 完全一致：立即加载、初始化、收 `app.ready`、逆序 shutdown → destroy、退出 0（向后兼容）。
3. `app run --foreground`：阻塞运行；Ctrl-C / 发 SIGTERM 后打印 stop 请求、走完整 shutdown → destroy → 卸载、退出 0；Windows 下关控制台窗口同样优雅退出。
4. 测试可在不发信号的情况下通过 `requestStop()` 驱动完整生命周期（可移植、CI 稳定）。
5. ASan 构建下完整链路无泄漏 / 无 UAF / 无跨 DLL 析构报错。
6. stub 构建全绿。
7. `check-layers.ps1` 通过（`stop_token.cpp` 的平台头只在 `.cpp` 内，不污染公共头）。
8. 所有仓库内插件清单 `api_version` = 2；故意放一个 `api_version: 1` 的清单会被加载拒绝（验证版本协商仍生效）。

## 9. 待确认点（请在批准时一并答复）

1. **`--foreground` 是否应成为 `app run` 的默认行为？** 当前规格默认「立即退出」（向后兼容、零风险），加 `--foreground` 才阻塞。若希望 `app run` 默认阻塞（更像服务框架），需同步调整 V3-4 冒烟预期与现有直接运行 `app.exe` 的脚本。**倾向：默认立即退出，`--foreground` 显式开启。**
2. **`kPluginApiVersion` 1→2 的 ABI 递增是否接受？** 这是给 `IPlugin` 加虚函数的必然结果；仓库内插件随宿主重编译，外部 v1 插件被版本协商拒绝。若希望避免 ABI 递增，可退而不增 `destroy()` 虚函数、仅依赖析构（则 G3 不闭合，V3-5 退化为 stop + ASan）。**倾向：接受递增，闭合 destroy 阶段。**
3. **停止延迟用 50ms 轮询是否可接受？** 更低延迟需自管道/Windows event，V3-5 暂不做。**倾向：可接受。**
