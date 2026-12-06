# Day 0 环境就绪手册

> 目标：在写第一行业务代码之前，把编译、构建、测试、崩溃定位四套环境全部就绪并验证通过。
> 配套脚手架就在本目录，配置文件均已生成，可直接构建。

---

## 0. 本机现状检测（已实测）

| 工具 | 状态 | 版本 |
|---|---|---|
| CMake | ✅ 已装 | 3.31.5 |
| Git | ✅ 已装 | 2.55.0 |
| Conan | ✅ 已装 | 2.33.0 |
| Windows 10 SDK | ✅ 已装 | 在 `C:\Program Files (x86)\Windows Kits\10` |
| **编译器（MSVC/GCC/Clang）** | ❌ 缺失 | 无 |
| **Ninja** | ❌ 缺失 | 无 |
| **vcpkg** | ❌ 缺失 | 无（已有 Conan，可不装） |

**结论**：还差**编译器**和**Ninja**就能构建。这是唯一必须补的两项。

---

## 1. 编译环境（最优先）

### 1.1 安装编译器（二选一）

**方案 A：Visual Studio 2022 Build Tools（推荐，Windows 原生）**

```powershell
# 用 winget 安装（最简单）
winget install Microsoft.VisualStudio.2022.BuildTools --override "--wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

或下载 "Build Tools for Visual Studio 2022"，勾选 **"使用 C++ 的桌面开发"（Desktop development with C++）**，包含：
- MSVC 编译器（cl.exe）
- Windows 10/11 SDK（本机已有）
- CMake（本机已有，可跳过）

**方案 B：LLVM/Clang（跨平台，轻量）**

```powershell
winget install LLVM.LLVM
```

装好后 `clang-cl` 可用于 MSVC 兼容编译。

### 1.2 安装 Ninja（构建加速）

```powershell
winget install Ninja-build.Ninja
```

也可从 GitHub Releases 下载 `ninja-win.zip`，解压后把 `ninja.exe` 放到 PATH。

### 1.3 验证编译环境

```powershell
# 重新打开终端后执行
cl            # 应显示 Microsoft (R) C/C++ Optimizing Compiler 版本
ninja --version
cmake --version
```

> 关键：安装后**必须重开终端**，让 PATH 生效。若 `cl` 仍找不到，用 "x64 Native Tools Command Prompt for VS 2022" 终端。

---

## 2. 构建环境

脚手架已配置好，直接用：

```bash
cd E:/github/apps/cpp-env-bootstrap

# 用 Ninja 生成器配置（推荐）
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release

# 构建
cmake --build build

# 运行
./build/bin/app.exe
```

### 2.1 脚手架关键设计

| 文件 | 作用 |
|---|---|
| `CMakeLists.txt` | 顶层，注入版本号 + commit hash，组织 core/插件/测试 |
| `cmake/CompilerOptions.cmake` | 统一编译选项 + **CRT 一致性**（Debug 全 /MDd，Release 全 /MD） |
| `cmake/Sanitizers.cmake` | ASan/UBSan/TSan 开关，独立构建 |
| `cmake/Plugin.cmake` | `add_core_plugin()` / `add_plugin_test()` 辅助函数 |
| `foundation/` | **统一基础库**：日志/配置接口与默认实现 + 事件总线 + 服务注册表 + 插件 SDK（`IPlugin`/`PluginContext`/`PLUGIN_REGISTER`）+ 通用工具（Result/ScopeGuard/string/path/id/time/assert/format）+ 并发（cancellation_token/thread_pool/task_queue）+ 系统集成（runProcess 子进程 / IFileWatcher 目录监听）+ 文件 I/O（atomic_write/大文件行索引）+ 压缩（gzip/zip）+ KV（SQLite/内存）+ JSON + JSON-RPC + WebSocket + 崩溃捕获（minidump/backtrace）+ AI 适配层（OpenAI 兼容，普通/流式）+ 密码学（SHA-256/HMAC-SHA256/AES-256-GCM/安全随机/secureErase）+ 密钥保险箱（IKeyVault，内存/AES-GCM 文件后端）+ TLS（HTTPS 客户端）；插件只依赖这一层 |
| `include/core/` | 宿主公开头文件（`application.h` / `plugin_loader.h` / `core_api.h`）——只含宿主实现，不含基础设施与插件 SDK |
| `core/src/` | core 实现 + Composition Root（main） |
| `plugins/network/` | 示例插件（自注册演示，通过 `PluginContext` 使用注入依赖） |
| `tests/` | GTest 单元测试 + foundation 测试 + 插件生命周期测试 |

### 2.1.1 分层与依赖注入

```
Composition Root（core/src/main.cpp）
  └─ 唯一决定注入哪个 ILogger / IConfig 实现
       ↓
core.dll（宿主实现：Application / PluginLoader / 版本信息）
  └─ 只持有 ILogger& / IConfig&，不创建具体实现
       ↓
插件层（network / 业务插件）
  └─ 只链接 foundation.dll，通过 PluginContext 接收注入依赖
       ↓
foundation.dll（基础设施 + 插件 SDK，统一命名空间 appfw）
  ├─ 事件总线 EventBus / 服务注册表 ServiceRegistry
  ├─ ILogger / IConfig 接口 + StdoutLogger / NullLogger / MapConfig
  ├─ 插件 SDK：IPlugin / PluginContext / PluginRegistry / PLUGIN_REGISTER
  ├─ 通用工具：Result / ScopeGuard / string / path / id / time / assert / format
  ├─ 并发：CancellationToken / ThreadPool / TaskQueue
  ├─ 文件 I/O：atomicWrite / LineIndex（大文件行索引，>100MB 不读全文入内存）
  ├─ 压缩：gzip 内存/文件流式压缩，zip 归档创建/解压/列举（防 zip-slip）
  ├─ KV：IKvStore 接口 + SQLite 后端（互斥串行、持久化）+ 纯内存后端（降级用）
  ├─ 数据库与迁移：ISqliteDatabase 连接抽象 + 带 ? 绑定参数的 exec/execute/query；
  │                runMigrations 版本化 schema 迁移（每条独立事务、失败回滚停止、幂等）；
  │                SqlValue 五类存储值 + SqlQuery 轻量查询构造器（SQLite 关闭时走桩）
  ├─ 缓存：TtlLruCache<K,V> 线程安全泛型 TTL-LRU（容量淘汰 + 惰性过期，纯标准库零依赖）
  ├─ 系统集成：runProcess（子进程重定向/超时/取消）/ IFileWatcher（文件变化监听）
  ├─ 崩溃捕获：installCrashHandler（Windows unhandled exception + MiniDump；POSIX signal + backtrace）
  ├─ 密码学：SHA-256 / HMAC-SHA256 / AES-256-GCM / 安全随机 / secureErase（mbedTLS 后端，公开 API 零第三方符号）
  ├─ 密钥保险箱：IKeyVault 接口 + 内存后端 + AES-GCM 加密文件后端（主密钥 32 字节，错密钥/篡改不可解）
  ├─ TLS：`APPFW_USE_MBEDTLS` 开启后 `IHttpClient` 支持 `https://`（httplib mbedTLS 后端）
  ├─ AI：IAiClient 传输无关接口 + OpenAI 兼容 Chat Completions（普通/流式，复用 IHttpClient）
  └─ 序列化与 IPC：json / JsonRpcDispatcher / IWebSocketServer
       （第三方 nlohmann / ixwebsocket / mbedtls 仅存在于 foundation 内部，产品不直接引用）
```

**分层要点**：`EventBus` / `ServiceRegistry` 是与宿主无关的基础设施，插件 SDK（`IPlugin` 等）是插件契约——它们都放在 `foundation`，这样第三方插件编译时只需链接 `foundation`，不必链接宿主 `core`。`core` 只剩宿主实现（插件加载器、应用装配、版本信息）。全项目统一在 `appfw` 命名空间下。

**日志/配置不是插件，也不是全局函数**：接口在 foundation，实现由 `main()` 在启动时选择并显式注入。core 和插件都只依赖接口，所以开发可用 `StdoutLogger`，测试可注入 `CapturingLogger`，性能模式可换 `NullLogger`，无需修改业务代码。

```cpp
// main.cpp：Composition Root
appfw::MapConfig config;
config.loadFromFile("app.conf");
auto logger = makeLogger(config);              // 唯一决定实现的地方
return appfw::runApplication(argc, argv, *logger, config); // 显式注入 + CLI 子命令分发

// 插件：只使用注入的接口（插件只链接 foundation，include 路径都是 <foundation/...>）
bool initialize(const appfw::PluginContext& ctx) override {
  logger_ = ctx.logger.withContext(info_.name);
  logger_->info("network plugin initializing");
  auto* bus = ctx.services.getService<appfw::EventBus>();
  return bus != nullptr;
}
```

`withContext()` 派生带上下文的子 logger，替代全局 `setContext()`，没有跨场景污染的全局状态。模块内部若觉得层层传 logger 太啰嗦，可用 `appfw::ScopedLogger` + `logInfo()` / `logError()`；边界处仍然显式注入。

**CLI 子命令与外部插件清单**：`app` 入口支持子命令 `run`（默认）、`version`、`list-plugins`、`stop`、`status`、`help`；未知命令打印帮助并以退出码 2 结束。每个插件 DLL 可在同级放置 `<name>_plugin.json` 清单，宿主在 `LoadLibrary` 前读取。清单有两种形态（二选一）：**单对象**（一个 DLL 一个插件，现状）或 `{"schema_version":1,"plugins":[...]}` **数组**（一个 DLL 多个插件，V3-8）。每个条目 `name`/`version` 必填，可选 `api_version`/`description`/`dependencies`/`provides`/`requires`。`schema_version` 缺省视为 1，当前仅支持 1；显式非整数或更高版本 → 该 DLL 拒绝加载（避免用旧语义误读新格式）。声明的 `api_version` 与宿主 `kPluginApiVersion` 不一致则拒绝：单条目清单拒绝整个 DLL，多条目清单只拒绝该条目、同 DLL 其余插件照常（V3-8）。所有插件的 `provides` 汇总为全局能力集，`requires` 未满足的插件跳过（能力协议）。`PLUGIN_REGISTER(Class, "name", "ver", dep1, dep2...)` 在注册时携带依赖；**一个 DLL 注册多个插件**用 `PLUGIN_ENTRY_BEGIN()` / `PLUGIN_ENTRY_ADD(Class,"name","ver",deps...)` / `PLUGIN_ENTRY_END()`（V3-8，与 `PLUGIN_REGISTER` 互斥）。宿主据此拓扑排序初始化顺序（被依赖方先初始化，shutdown 与 destroy 均逆序）。`list-plugins` 只读清单、不加载 DLL，输出每条目的 `(schema N)` 与来源文件。当前 `kPluginApiVersion = 2`（V3-5 给 `IPlugin` 增加了 `destroy()` 虚函数，vtable 布局变化，旧 v1 插件会被版本协商拒绝）。

**插件生命周期（V3-5）**：`initialize → 运行 → shutdown → destroy → 析构`。`destroy()` 在 `shutdown()` 之后、插件对象析构之前、DLL 仍在内存时调用（逆序），用于释放在 `initialize` 中获取、不宜在 `shutdown` 释放的资源；宿主保证对每个成功创建的插件恰好调用一次 `destroy()`（含初始化失败回滚路径）。`run`（默认）跑完生命周期立即退出；`app run --foreground` / `app run -f`（或配置 `app.foreground=true`）会在发布 `app.ready` 后阻塞，直到收到 Ctrl-C / SIGTERM（Windows 还含控制台关闭/中断事件）触发优雅停止：依次执行 shutdown → destroy → 析构，退出码 0。停止请求通过进程级 `appfw::requestStop()` 原子标志传播，信号处理器只做原子写，保持异步信号安全。

**跨进程控制通道（V3-9）**：`app run --foreground` 在扫描/加载插件之前启动控制通道——先对 pidfile 加独占文件锁（Windows 禁止共享句柄 / POSIX `flock LOCK_EX|LOCK_NB`），再复用 RPC 传输层（命名管道 / Unix 套接字）挂出两个内置方法。`app stop` 连接运行中实例调用 `app.stop`：对端仅执行 `requestStop()`，前台轮询退出后走与 Ctrl-C 完全一致的 shutdown → destroy 路径并退出 0，`stop` 打印 `stopped instance pid <pid>` 返回 0。`app status` 调用 `app.status`，打印 `pid` / `version (commit)` / `started_at` / `plugins`（仅含成功 initialize 的插件）。无运行实例时两者均打印 `no running instance` 并返回 0（幂等、脚本友好）；连接成功但调用失败返回 1；桩构建（`APPFW_USE_NLOHMANN=OFF`）下控制通道不可用，`stop`/`status` 提示后返回 2，`run --foreground` 仍可用 Ctrl-C / SIGTERM 停止。**单实例守卫**：pidfile 锁被占用时第二个 `run --foreground` 打印 `already running` 并退出 1，不加载任何插件（Windows 命名管道允许同名多实例，端点绑定无法充当守卫，故用 pidfile 文件锁）；上次崩溃残留的 pidfile 无进程持有锁，下次启动自动覆盖回收；正常退出时删除 pidfile。配置键：`app.control.endpoint`（逻辑端点名，缺省 `app-control`）、`app.control.pidfile`（缺省 `<tmp>/appfw-<endpoint>.pid`），`run`/`stop`/`status` 三端共用。

```bash
app.exe run --foreground        # 终端 1：前台运行（挂控制通道）
app.exe status                  # 终端 2：pid / version (commit) / started_at / plugins
app.exe stop                    # 终端 2：优雅停止，前台退出 0
```

### 2.2 构建产物

```
build/bin/
├── app.exe              # 主程序
├── core.dll             # 核心库
├── foundation.dll       # 基础库（日志/配置/事件总线/服务注册表/插件 SDK）
└── plugins/
    └── network_plugin.dll
```

---

## 3. 测试环境

### 3.1 单元测试

```bash
ctest --test-dir build --output-on-failure
```

测试框架 GTest 由 `FetchContent` 自动拉取（见 `tests/CMakeLists.txt`），无需手动安装。

已包含的测试：
- `test_service_registry.cpp`：服务注册/获取/释放
- `test_event_bus.cpp`：事件总线订阅/发布/flush/生命周期，含 `subscribeAll` 通配订阅（回调同时拿到 topic 与 payload）、与精确订阅共存、`clear(topic)` 不影响通配
- `test_foundation.cpp`：`StdoutLogger` / `NullLogger` / `MapConfig` / `CapturingLogger`，验证实现可替换
- `test_utils.cpp`：Result / ScopeGuard / string / path / id / time / assert / format
- `test_concurrency.cpp`：CancellationToken / ThreadPool / TaskQueue
- `test_io.cpp`：file_utils / LineIndex（含 >100MB 大文件行索引）
- `test_compression.cpp`：gzip 内存/文件往返与损坏检测、zip 创建/解压/列举与非法条目名拒绝
- `test_sqlite_kv.cpp`：SQLite KV 增删查改/前缀列举/持久化/并发，内存后端行为
- `test_process.cpp` + `process_probe.cpp`：子进程退出码、stdin/stdout/stderr、超时/取消、流式回调、输出上限
- `test_file_watcher.cpp`：目录监听新增/修改/删除/重命名、递归、回调异常隔离
- `test_crash_handler.cpp` + `crash_probe.cpp`：安装/卸载幂等；子进程真实崩溃后验证 minidump/报告与元信息落盘
- `test_ai.cpp`：OpenAI 兼容适配器的请求构造、响应解析、SSE 流式拼接、错误状态/非法 JSON、消费方提前停止
- `test_http_core.cpp` / `test_http_stream.cpp` / `test_http_file.cpp` / `test_http_routing.cpp`：HTTP 客户端/服务端、流式上传下载、文件传输、路由与参数/百分号解码（TLS 开启时验证 https base URL 被接受）
- `test_json.cpp` / `test_json_rpc.cpp`：JSON 封装与 JSON-RPC 分发
- `test_websocket.cpp` + `smoke_ws.mjs`：WebSocket 接口契约 + Node 客户端端到端冒烟（ping→pong、shutdown→退出 0）
- `test_network_lifecycle.cpp`：插件通过 `PluginContext` 使用注入日志；依赖缺失时返回 false 而非崩溃
- `test_crypto.cpp`：SHA-256 / HMAC-SHA256 已知向量、AES-256-GCM 往返与篡改/错密钥拒绝、安全随机、secureClear（mbedTLS 关闭时走桩分支）
- `test_key_vault.cpp`：内存 CRUD；文件保险箱持久化/重开、错主密钥与篡改不可解（mbedTLS 关闭时走桩分支）
- `test_sqlite_database.cpp`：ISqliteDatabase 连接/DDL/带参执行、int/double/text/blob/null 五类存储读写、错误处理；SqlQuery 构造器拼装与数据库往返；KV 共享同一连接（SQLite 关闭时走桩分支）
- `test_migration.cpp`：版本化迁移应用、幂等重跑、乱序输入按版本排序、失败回滚并停止、多语句 upSql（SQLite 关闭时走桩分支）
- `test_ttl_cache.cpp`：TTL-LRU 命中/过期/容量淘汰/访问顺序刷新/单条 TTL 覆盖/并发（纯标准库，无 SQLite 也运行）
- `test_rpc_transport.cpp`：跨进程 RPC 传输（Windows 命名管道 / POSIX Unix 套接字），NDJSON 帧、`call`/`notify` 往返、`broadcastNotification` 多客户端送达、全双工；`rpcEndpoint` 地址解析。nlohmann 关闭时验证工厂返回 disabled（桩分支）
- `test_rpc_bus_bridge.cpp`：`RpcBusBridge` 把 EventBus 与 RPC 连接桥接——对端 `bus.publish`→本地订阅、本地 publish→对端 `bus.event` 广播、多客户端、与普通 RPC 共存；`EventBus::subscribeAll` 通配订阅支撑转发
- `test_plugin_manifest.cpp`：外部插件清单 JSON 解析——必填 `name`/`version`、可选字段默认值、非法根/缺字段/坏 JSON 拒绝；**`schema_version` 校验**（缺省=1、非整数/越界拒绝）、单对象与 `plugins` 数组多条目解析及二者互斥（V3-8）；nlohmann 关闭时走桩分支
- `test_plugin_ordering.cpp`：`PluginRegistry::topologicalOrder()` 拓扑排序——依赖先于依赖方、同层字母序平局、缺失依赖与成环进入 `skipped`（附原因）、自依赖忽略、跨调用确定性
- `test_cli.cpp`：`CliApp` 子命令分发——默认 `run`、显式命令透传剩余参数、未知命令返回 2、`-h`/`--help`/`help` 返回 0
- `test_plugin_load_order.cpp` + `fake_plugins/{alpha,beta}_plugin`：端到端——扫描→读清单→版本协商→按依赖拓扑排序→能力校验→按序初始化，断言被依赖方（alpha）先于依赖方（beta）初始化；同时断言 shutdown/destroy 逆序、且 destroy 发生在 shutdown 之后（V3-5）
- `test_plugin_multi.cpp` + `fake_plugins/multi_plugin` + `tests/multi_plugin.json`（V3-8）：一 DLL 多插件端到端——`multi_plugin.dll` 用 `PLUGIN_ENTRY_BEGIN/ADD/END` 注册 multi_a/multi_b（multi_b 依赖 multi_a），配 `plugins` 数组清单，断言两条目均初始化、multi_a 先于 multi_b、shutdown/destroy 逆序；并验证清单中某条目 `api_version` 不匹配时只跳过该条目、其余照常
- `test_plugin_destroy.cpp`：foreground 运行中由独立线程触发 `requestStop()`，断言完整 init→shutdown→destroy 生命周期、逆序 destroy、退出码 0（V3-5）
- `test_stop_token.cpp`：`requestStop()`/`isStopRequested()`/`resetStopForTesting()` 语义与 `installStopSignalHandler()` 幂等性（V3-5）
- `test_app_e2e.cpp`（V3-6，`e2e`）：用 `runProcess` 拉起真实 `app.exe` 子进程，验证 `version` 输出 `Plugin API version: 2`、`list-plugins` 列出 `network (api 2)`、`run` 走完加载→就绪→shutdown→destroy 全链路并退出 0、`api_version:1` 清单被拒绝、未知命令退出码 2；`list-plugins` 展示一个文件多条目与 `(schema 1)`（V3-8）；V3-9 跨进程控制——`run --foreground` 就绪后经独立 `app.exe status`/`stop` 子进程验证快照（pid/plugins）、优雅停止（前台退出 0、shutdown/destroy 完整、pidfile 清理）、第二个 foreground 实例被拒（退出 1、`already running`、不加载插件）、无实例时 `status`/`stop` 返回 0 且提示 `no running instance`
- `test_rpc_e2e.cpp` + `rpc_probe.cpp`（V3-6，`e2e`）：真实跨进程 RPC——`rpc_probe server` 跑在独立 OS 进程（命名管道 / Unix socket），测试进程做 client，断言 `add{a,b}` 跨进程往返结果，再 `call("quit")` 让 server 优雅退出并断言退出码 0（区别于 `test_rpc_transport` 的同进程双端点）
- `test_control.cpp`（V3-9，`integration`）：`ControlServer`（core 内部组件，core 为隐藏可见性共享库、符号不导出，测试直接编译其源文件）+ 真实平台 RPC 客户端——`app.status` 快照字段（pid/version/commit/started_at/plugins）、`setPlugins` 后快照更新、`app.stop` 置位进程级停止标志并返回 `stopped/pid`、同 pidfile 第二实例拒绝、stale pidfile 回收、`stop()` 清理 pidfile
- `bench/bench_event_bus.cpp`（`benchmark`）：EventBus publish / flush / 多 handler / 多 topic / 并发 publish / handler work
- `bench/bench_ttl_cache.cpp`（`benchmark`）：TTL-LRU 命中 / 未命中 / 容量淘汰 / 过期清除 / 读写混合扫参
- `bench/bench_task_queue.cpp`（`benchmark`）：TaskQueue push/pop 与批量吞吐、ThreadPool submit 往返与批量等待
- `bench/bench_json_rpc.cpp`（`benchmark`）：已解析 json 的 dispatcher 分发、method-not-found、notification
- `bench/bench_rpc_codec.cpp`（`benchmark`）：NDJSON 文本 `handle()` 全链路（parse→dispatch→dump）
- `bench/bench_kv_store.cpp`（`benchmark`）：内存后端 put/get/list；SQLite 后端 put/get（编译期门控）
- `bench/bench_crypto.cpp`（`benchmark`）：SHA-256 / HMAC-SHA256 / AES-256-GCM 加解密（mbedTLS 门控）
- `bench/bench_compression.cpp`（`benchmark`）：gzip 压缩/解压，可压缩与伪随机数据（zlib 门控）

新增 `scripts/check-layers.ps1`：分层守卫——断言 foundation 不反向依赖 core、且第三方符号/头只出现在 foundation 内部（core/插件/产品/测试零第三方引用）。

**第三方依赖开关**（顶层 `CMakeLists.txt`）：`APPFW_USE_NLOHMANN`（默认 ON）、`APPFW_USE_IXWEBSOCKET`（默认 ON）、`APPFW_USE_CPPHTTPLIB`（默认 ON）、`APPFW_USE_FMT`（默认 OFF）、`APPFW_USE_ZLIB`（默认 ON，gzip）、`APPFW_USE_MINIZ`（默认 ON，zip）、`APPFW_USE_SQLITE`（默认 ON，KV 后端）、`APPFW_USE_MBEDTLS`（默认 ON，密码学 + TLS/HTTPS）。关闭时对应模块编译为桩（功能不可用但保证可编译），第三方库经 FetchContent 引入、SYSTEM 包含隔离其警告，且**只允许出现在 foundation 内部**。

### 3.2 Sanitizer 构建（崩溃预防）

```bash
# Linux / macOS（ASan + UBSan）
cmake -S . -B build-asan -DENABLE_ASAN=ON -DENABLE_UBSAN=ON -DCMAKE_BUILD_TYPE=Debug -G Ninja
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

> Windows + MSVC 支持 `/fsanitize=address`（ASan），但 UBSan/TSan 主要靠 GCC/Clang。CI 里用 ubuntu-latest 跑 sanitizer  job。

### 3.3 测试体系分层

| 层级 | 状态 | 说明 |
|---|---|---|
| 单元测试 | ✅ | 进程内单组件，无网络 / 无子进程 |
| 插件生命周期测试 | ✅ | 插件加载 / 初始化 / shutdown / destroy 顺序与幂等 |
| 集成测试 | ✅ | 进程内多组件协作或本地回环网络（RPC / HTTP / WebSocket / 插件加载） |
| 端到端测试 | ✅ | 真实子进程（`app.exe` / `rpc_probe`）或外部客户端（Node） |
| 基准测试 | ✅ | Google Benchmark，8 个可执行文件，`ctest -L benchmark` |

V3-6 起用 CTest `LABELS` 分层，可按层选择运行（不带 `-L` 仍跑全量）：

```bash
ctest --test-dir build -L unit          # 仅单元测试
ctest --test-dir build -L integration   # 集成测试
ctest --test-dir build -L e2e           # 端到端测试（含真实子进程，超时建议放宽）
ctest --test-dir build -L benchmark     # 性能基准（需先 -DBUILD_BENCHMARK=ON 构建）
```

CI 中 `e2e` job 只跑 `-L e2e` 并放宽超时；`build-test` / `sanitize` 仍全量跑，保证无漏；`benchmark` job 独立、非阻塞，只构建基准并上传 JSON。

**基准构建与运行**（`BUILD_BENCHMARK` 默认 OFF，不影响普通构建）：

```bash
cmake -S . -B build-bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DBUILD_BENCHMARK=ON
cmake --build build-bench --parallel
ctest --test-dir build-bench -L benchmark --output-on-failure
# 结果 JSON：build-bench/bench-results/*.json（ctest 每次都会重写）

# 单目标细跑 / 多轮取稳定值
build-bench/bin/bench_json_rpc --benchmark_repetitions=5 --benchmark_report_aggregates_only=true
```

基线不做自动阈值判定（CI 硬件抖动会制造误报），退化靠对比 JSON 中 `.benchmarks[].real_time` 人工确认。

---

## 4. 崩溃定位

### 4.1 两个层面

- **开发期**：Sanitizer（见 3.2）+ 断言，主动发现
- **线上**：crashpad/breakpad 生成 minidump + 符号服务器解析

### 4.2 脚手架已埋好的钩子

- `main.cpp` 在最前面初始化 `CrashHandler`（当前为占位实现，仅保存版本 + commit hash，不产生 dump）
- `PluginRegistry::setCurrentPlugin()` 已记录当前执行插件名（**预埋**：`CrashHandler` 目前尚未读取，接入 crashpad 时写入 minidump）
- `CompilerOptions.cmake` 让 Release 也保留 PDB → 符号化必需
- `tools/archive_symbols.py` → CI 自动归档 PDB

### 4.3 线上崩溃链路（后续接入）

```
崩溃 → CrashHandler 捕获 → minidump（含插件列表/当前插件名/版本）
  → 上传 → 符号服务器用 PDB 解析 → 定位到具体文件行号 + 插件
```

**推荐**：Google Crashpad（跨平台、功能完整）。接入时把 `main.cpp` 里的占位 `CrashHandler` 换成 crashpad 实现即可，接口已预留。

### 4.4 符号归档（现在就能验证）

```bash
python tools/archive_symbols.py build/bin build/symbols
```

应输出归档的 `.pdb` 文件数量。CI 里已配置自动归档步骤。

---

## 5. 环境自检

```powershell
powershell -ExecutionPolicy Bypass -File tools\verify_env.ps1
```

输出每项工具的状态，缺失项标红。

---

## 6. 完整验收清单（全部通过才算 Day 0 完成）

- [ ] `cl` 或 `clang-cl` 可用（编译器就位）
- [ ] `ninja --version` 有输出
- [ ] `cmake -S . -B build -G Ninja` 配置成功
- [ ] `cmake --build build` 构建成功
- [ ] `./build/bin/app.exe` 运行，输出插件加载信息
- [ ] `ctest --test-dir build --output-on-failure` 全部通过
- [ ] Sanitizer 构建 + 测试通过
- [ ] `python tools/archive_symbols.py` 能归档 PDB
- [ ] CI workflow 配置完成（push 后自动构建+测试）

---

## 7. 环境就绪后再开始开发

四套环境的关系：

```
编译环境（编译器）→ 构建环境（CMake/Ninja）→ 测试环境（GTest/Sanitizer）→ 崩溃定位（crashpad/符号）
      ↓                    ↓                      ↓                        ↓
   能编译              能一致地产出            敢改代码                 线上可查
```

按 1→2→3→4 顺序补齐，每步用 `verify_env.ps1` 和实际构建验证。全部通过后，再按前面的插件架构/划分文档开始写业务代码。

---

*本脚手架与前面的架构、划分、外层设施文档配套：那些文档定设计，这里给可执行的落地环境。*
