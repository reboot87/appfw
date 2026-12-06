# V3-9 设计规格：跨进程 `app stop` / `app status` 控制通道

- 版本：V3-9（已确认，待实现）
- 日期：2026-12-06
- 前置：V3-3（RPC 传输层：命名管道 / Unix 套接字 + NDJSON + JsonRpcDispatcher）、V3-4（清单/拓扑排序）、V3-5（destroy/优雅停止/foreground）、V3-6（测试分层/e2e）、V3-7（基准）、V3-8（清单 schema/多插件）均已完成并推送
- 当前基线：`build-all` 303/303 通过（unit 224 / integration 71 / e2e 8），`build-stub` 184/184，`build-bench` 8/8，`check-layers` 通过；HEAD `811f338`，工作区干净

## 1. 背景与现状

本主题是 V3-5 规格中**明确记录的非目标（defer）**：

- V3-5 §3 非目标：「**不做跨进程 `app stop`**：不引入 pidfile / socket 等 IPC 去停另一个实例——V3-5 只保证当前进程的优雅停止。」
- V3-5 §1 已知限制：`run --foreground` 目前只能靠 Ctrl-C / SIGTERM 停止。

实测现状（已核对代码）：

| 维度 | 现状（文件 / 行号） | 问题 |
|---|---|---|
| foreground 停止方式 | [application.cpp L317-323](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/core/src/application.cpp#L317-L323) 轮询 `isStopRequested()`（50ms）；停止标志只能由 [main.cpp L42](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/core/src/main.cpp#L42) 安装的信号处理器（Ctrl-C/SIGTERM）触发 `requestStop()` | 无脚本化/远程停止手段，CI 容器、Windows 服务、自动化运维无法优雅关 |
| 跨进程控制 | 全仓 `grep pidfile|controlEndpoint|app.stop` 无匹配 | 无 `app stop` / `app status`，运维盲区 |
| RPC 传输层 | 已具备：[rpc_transport.h](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/foundation/include/foundation/rpc_transport.h)（`createRpcServer`/`createRpcClient`/`rpcEndpoint`，Windows 命名管道 / POSIX Unix 套接字 + NDJSON）、[json_rpc.h](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/foundation/include/foundation/json_rpc.h)（`JsonRpcDispatcher::registerMethod`）；`test_rpc_e2e` 已覆盖跨进程连通 | 能力齐备，但未用于应用自身控制 |
| 停止标志 | [stop_token.h](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/include/core/stop_token.h)：`requestStop()` 线程安全 + 异步信号安全（对 atomic 做 release store），`isStopRequested()` 幂等可读 | 任意线程调用 `requestStop()` 即可唤醒 foreground 轮询——控制通道只需调它，不必新造停止机制 |
| 单实例守卫 | 无；两个 `run --foreground` 可同时启动，各自加载插件 | 资源/端口冲突无防护 |
| status 信息源 | version/commit：`appVersion()`/`gitCommitHash()`；已加载插件：`runLifecycle` 内的局部 `init_order`，未对外暴露 | 需把快照放到控制通道可读取处 |
| 桩构建降级 | [rpc_transport.h L72](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/foundation/include/foundation/rpc_transport.h#L72)：无 `APPFW_HAS_NLOHMANN` 时 `createRpcServer` 返回 nullptr 并填充 error | `build-stub` 下控制通道不可用，需清晰降级提示，`-Werror` 干净 |
| 子进程 e2e 基建 | [test_app_e2e.cpp](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/tests/test_app_e2e.cpp) 用 `foundation/process.h` 的 `runProcess`（流式 `onOutput` 回调 + 超时）拉起真实 `app.exe` | 可复用：起 foreground 进程 → 流式输出中检测就绪 → 另一线程发 `app stop` → 断言前台退出码 0 |

结论：RPC 传输层与 `requestStop()` 原子标志都已就绪，缺口是**把它们接成一条应用控制链路 + pidfile 单实例守卫 + 两个 CLI 子命令**。

## 2. 目标

1. **`app stop`**：连接运行中实例的控制通道，发 `app.stop` 方法 → 对端调用 `requestStop()` → foreground 轮询退出 → 走完 shutdown / destroy → 前台进程退出 0；`app stop` 收到响应后返回 0。
2. **`app status`**：连接控制通道，发 `app.status`，返回运行实例的 `pid / version / commit / started_at / plugins`（已成功 initialize 的插件列表）；无实例时给出清晰提示。
3. **单实例守卫**：第二个 `run --foreground` 检测到已有实例运行 → 清晰报错并以非 0 退出，**不加载插件、不进入生命周期**。
4. **复用现有基础设施**：`rpc_transport` + `JsonRpcDispatcher` + `requestStop()`，**不新增第三方依赖**，不改变 `IPlugin` / `ServiceRegistry` / `PluginLoader` ABI。
5. **完全向后兼容**：非 foreground 的 `run`、无控制通道场景、桩构建（nlohmann OFF）下现有行为与退出码不变。
6. **测试与文档**：跨进程 e2e（stop / status / 单实例拒绝）、控制方法集成测试、build-stub 降级断言、README + project_memory 同步。

## 3. 非目标（范围冻结，V3-9 不做）

- **不做运行时热重载 / 插件卸载**：项目硬约束（`project_memory.md`）「暂不提供运行时卸载/热重载公开 API」。
- **不接 Crashpad**：属另一主题（V3-5 defer；README §4.3「线上崩溃链路」）。
- **不优化 foreground 50ms 轮询本身**：V3-5 另有 defer 项「停止延迟换自管道/事件对象」，本版不动；`requestStop()` 仍是唯一停止来源。
- **不做强杀 / `--force` kill 兜底**（决策点 4 若选 B 则本项作废并在实现中加入）。
- **不把控制通道做成插件可注册方法的通用 RPC 服务**：V3-9 仅内置 `app.stop` / `app.status` 两个方法。
- **不做依赖图导出 / 可视化**：V3-8 defer，另一主题。
- **不新增第三方依赖**。

## 4. 设计

### 4.1 控制通道模型

- **端点名**：config `app.control.endpoint`，缺省 `app-control`；由 `rpcEndpoint(name)` 解析为平台地址（Windows `\\.\pipe\app-control`，POSIX `<tmp>/appfw-app-control.sock`）。
- **服务端方法**（注册到 `JsonRpcDispatcher`）：
  - `app.stop`（无参）→ 调用 `requestStop()`，返回 `{"stopped": true}`；处理器立即返回，实际 shutdown 在 foreground 循环退出后异步进行。
  - `app.status`（无参）→ 返回快照：
    ```json
    { "pid": 1234, "version": "3.x", "commit": "811f338",
      "started_at": "2026-12-06T10:00:00Z", "plugins": ["network", "alpha"] }
    ```
- 方法处理器持有 `Application` 在启动控制通道时填入的快照（pid / version / commit / started_at / plugins = 已成功 initialize 的 `init_order`）。

### 4.2 pidfile 与单实例守卫（决策点 1 若选 A 生效）

- **路径**：config `app.control.pidfile`，缺省 `<tmp>/appfw-<endpoint>.pid`（与 POSIX 套接字同目录，避免权限问题）。
- **内容**：可读文本，含 `pid`、`endpoint`、`started_at`（供 `app stop`/`app status` 与运维直接读取）。
- **独占锁**：Windows `CreateFile` 禁止共享（`dwShareMode = 0`）；POSIX `flock(LOCK_EX | LOCK_NB)`。拿不到锁 → 判定已有实例 → 打印 `another instance is already running (pid <pid>)` 并退出 1。
- **stale 清理**：若 pidfile 存在但锁可获取（进程已崩溃残留）→ 覆盖写入，正常启动，避免崩溃残留阻塞重启。
- **生命周期**：RAII 对象在 `runLifecycle` 返回前析构 → 释放锁并删除 pidfile；正常退出 / 异常退出都清理（崩溃时除外，由下次启动的 stale 逻辑处理）。
- `app stop` / `app status` 先读 pidfile 拿 endpoint（若配置了自定义端点名也能找到），再连 RPC；连不上 → 「no running instance」。

> 若决策点 1 选 B（仅控制通道绑定检测）：跳过 pidfile；单实例守卫靠 `createRpcServer`/`start` 绑定失败（端点已被占用）判定，错误信息为「control endpoint already in use」。本规格其余部分不依赖 pidfile 存在。

### 4.3 `run --foreground` 接入控制通道（core/application.cpp）

在 [runLifecycle](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/core/src/application.cpp#L160) 的**阶段 5 之后、阶段 5.5（foreground 阻塞）之前**：

```
阶段 5 初始化完成（init_order 已确定、plugins_ 已填充）
  → 若 foreground_：
       构造 ControlServer（快照：pid/version/commit/started_at/plugins）
       抢占 pidfile + start()；失败 → error 日志 + 返回 1（不进 foreground）
  → 阶段 5.5 轮询 isStopRequested()（信号 或 app.stop 均可唤醒）
  → 阶段 6/6.5 shutdown/destroy（与现状完全一致）
  → runLifecycle 返回前 ControlServer 析构 → 停通道 + 删 pidfile
```

- 控制通道只在 `foreground_` 为真时启动（决策点 2）。非 foreground 的 `run` 行为不变（跑完生命周期立即退出）。
- `app.stop` 仅调 `requestStop()`，不直接操作插件；shutdown/destroy 仍由 `runLifecycle` 主流程负责，保证与 Ctrl-C 路径完全一致。

### 4.4 新增 CLI 子命令

在 [runApplication](file:///f:/project/product/apps/appfw/cpp-env-bootstrap/core/src/application.cpp#L410) 注册：

- **`stop`**：`createRpcClient(rpcEndpoint(endpoint))` → `call("app.stop")`。
  - 成功 → 打印 `stopped instance pid <pid>`，返回 0。
  - 连接失败（无实例）→ 打印 `no running instance`，返回 0（决策点 3 若选 B 则返回 1）。
- **`status`**：`createRpcClient` → `call("app.status")`。
  - 成功 → 格式化打印 `pid / version (commit) / started_at / plugins:` 列表。
  - 失败 → 打印 `no running instance`（决策点 3 退出码）。
- **桩构建降级**（`APPFW_HAS_NLOHMANN` 未定义）：`createRpcClient` 返回 nullptr → 打印 `control channel unavailable (built without json support)`，返回 2；与 `list-plugins` 桩提示同风格。
- 端点名从 config `app.control.endpoint` 读取（`app stop`/`status` 与 `run` 读同一配置，保证默认一致）。

### 4.5 失败与冲突策略

| 场景 | 行为 |
|---|---|
| `run --foreground` 控制端点已被占用 / pidfile 锁被占 | 不加载插件、不进 foreground；打印 `another instance is already running`，退出 1 |
| pidfile 存在但进程已死（stale） | 锁可获取 → 覆盖写入，正常启动 |
| `app stop` 时无运行实例 | 打印 `no running instance`，退出码见决策点 3 |
| `app status` 时无运行实例 | 打印 `no running instance`，退出码见决策点 3 |
| `run --foreground` 期间崩溃（未走 shutdown） | pidfile 残留；下次启动 stale 逻辑清理；控制端点由 OS 回收 |
| 桩构建（nlohmann OFF） | 控制通道不可用，`stop`/`status` 降级提示返回 2；`run --foreground` 仍可通过 Ctrl-C 停止（不报错，仅不提供远程控制） |

### 4.6 文件改动清单

新增：

- `cpp-env-bootstrap/core/src/control_server.h`（core 内部头，不进 `include/core`）
- `cpp-env-bootstrap/core/src/control_server.cpp`（`ControlServer`：封装 dispatcher 注册 + 快照 + pidfile RAII + server start/stop）
- `cpp-env-bootstrap/tests/test_control.cpp`（集成：直接构造 `ControlServer`，客户端 `call` 验证 `app.stop`/`app.status` 返回字段与 stop 标志置位）

修改：

- `cpp-env-bootstrap/core/src/application.cpp`（foreground 启动/停止控制通道；注册 `stop`/`status` 子命令；把 `init_order` 快照传入控制通道）
- `cpp-env-bootstrap/core/CMakeLists.txt`（加入 `control_server.cpp`，链接 foundation；门控 stub 编译）
- `cpp-env-bootstrap/tests/test_app_e2e.cpp`（跨进程：foreground 就绪后发 stop → 断言前台 exit 0 + shutdown/destroy 输出；status 运行中/停止后两态；第二个 foreground 被拒）
- `cpp-env-bootstrap/tests/CMakeLists.txt`（注册 `test_control`）
- `cpp-env-bootstrap/README.md`（新增「控制通道：app stop / app status」章节）
- `project_memory.md`（追加 V3-9 约定）

不改动：`PluginLoader` / `PluginRegistry` / `ServiceRegistry` / `EventBus` 公开接口与 ABI、拓扑排序、V3-7 基准、foreground 轮询实现。

### 4.7 分层约束

- `ControlServer` 位于 **core**，依赖 **foundation** 的 `rpc_transport` / `json_rpc` / `stop_token` / `result` —— core → foundation 是允许方向。
- 不把 nlohmann 头或平台头（windows.h / sys/socket.h）带入 `include/core`；平台实现封装在 control_server.cpp 内（与 `stop_token.cpp` 平台门控同风格）。
- `check-layers` 必须保持通过。

## 5. 测试计划与验收标准

1. **`build-all`（nlohmann ON）**：
   - `test_control`（integration）：`ControlServer` 启动后，客户端 `app.status` 返回含 `pid/version/commit/plugins` 的正确快照；`app.stop` 返回 `stopped:true` 且 `isStopRequested()` 变 true。
   - `test_app_e2e`（e2e）：
     - 起 `app run --foreground`（流式输出）→ 检测到 `running in foreground` 后在工作线程发 `app stop` → 断言前台进程 `exitCode == 0` 且输出含 `shutdown phase` / `destroy phase` / `plugins cleared`。
     - 运行中 `app status` 输出含 pid 与 `plugins:`；停止后 `app status` 输出 `no running instance`。
     - 同时起第二个 `app run --foreground` → 断言退出码非 0 且输出含 `already running`；不加载插件（无 `plugin loaded` 输出）。
     - pidfile 清理：前台正常退出后 pidfile 不存在。
2. **`build-stub`（nlohmann OFF）**：`stop`/`status` 走降级分支返回 2 且提示正确；`run --foreground` 不报错、Ctrl-C 路径不变；`-Werror` 干净（跨 `#ifdef` 未用参数顶部 `(void)`）。
3. **`check-layers` 通过**。
4. **`build-bench` 8/8 不受影响**（`BUILD_BENCHMARK` 默认 OFF）。
5. **现有基线不回归**：原 303/184 用例全部通过；`run`/`version`/`list-plugins` 行为与退出码不变。
6. **README**：`app stop` / `app status` / 控制通道 / pidfile 描述与实际 CLI 一致、可执行。

## 6. 决策确认（已确认，2026-12-06）

用户选择：**A / A / A / A**

1. **单实例守卫方式**：**A 写 pidfile + 控制通道** —— pidfile 用独占文件锁（Windows 禁止共享 / POSIX `flock LOCK_EX|LOCK_NB`），崩溃残留由下次启动的 stale 逻辑清理；端点名 config `app.control.endpoint`，缺省 `app-control`。✅
2. **控制通道启动时机**：**A 仅 `run --foreground` 启动** —— 非 foreground 的 `run` 跑完生命周期即退出，不启动控制通道，行为与现状一致。✅
3. **无运行实例退出码**：**A 返回 0** —— `app status` / `app stop` 在无实例时打印 `no running instance` 并返回 0，幂等、脚本友好。✅
4. **`app stop` 是否强杀**：**A 不做强杀** —— 仅发优雅停止请求（`requestStop` → shutdown / destroy），不提供 `--force`；强杀兜底另开主题。✅

状态：设计已确认，等待「批准，开始实现」指令后再动代码。
