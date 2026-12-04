# V3-6 设计规格：集成 / 端到端测试基础设施

- 版本：V3-6（已确认，待实现）
- 日期：2026-12-04
- 前置：V3-3（跨进程 RPC + EventBus 桥接）、V3-4（CLI/依赖排序/外部清单）、V3-5（destroy/优雅停止/foreground）已完成并推送
- 当前基线：`build-all` 281/281 通过，`build-stub` 184/184 通过，CI 有 `build-test`（Windows Release 全量）+ `sanitize`（Ubuntu ASan/UBSan 全量）

## 1. 背景与现状

README 3.3「测试体系分层（目标）」明确写着「集成测试 待补 / 端到端测试 待补」，但一直未落地。现状盘点：

| 维度 | 现状 | 问题 |
|---|---|---|
| 跨进程 RPC | `tests/test_rpc_transport.cpp` 首行自述「同进程内起 server + client」 | 从未验证**两个真实 OS 进程**通过命名管道/Unix socket 往返 |
| 插件全链路 | `test_plugin_load_order` / `test_plugin_destroy` 都在**测试进程内**调用 `runApplication` | 没有拉起真实 `app.exe` 子进程，未验证 CLI 分发 + 插件加载 + 退出码 + 日志的端到端行为 |
| CTest 标签 | 281 个用例平铺，无任何 `LABELS` | 无法按层选择/设不同超时，CI 无法区分层次 |
| CI | 只有「全量单测」+「全量 sanitizer」 | 无 E2E job；层次不可见 |

已有可复用底座：
- `foundation/include/foundation/process.h`：`runProcess(options, timeoutMs, stdinData, cancellationToken)`，支持超时强杀、取消、`onOutput` 流式回调、工作目录/环境变量注入。是 E2E 拉起子进程的现成能力。
- `tests/test_process.cpp` + `process_probe.cpp`：已有的「子进程探针」模式（`PROCESS_PROBE_PATH` 编译定义 + `add_dependencies`），可直接沿用其工程范式。
- `tests/CMakeLists.txt`：`add_plugin_test()`（`cmake/Plugin.cmake`）与 `gtest_discover_tests()` 两种注册方式并存。

## 2. 目标

1. **CTest 标签分层**：引入 `unit` / `integration` / `e2e` 三类标签，现有用例全部归类，可 `ctest -L unit|integration|e2e` 分别运行。
2. **真实子进程 E2E**：新增 `test_app_e2e`，用 `runProcess` 拉起真实 `app.exe`，验证 `version` / `list-plugins` / `run`（加载→就绪→shutdown→destroy→退出 0）/ v1 清单拒绝 / 未知命令退出码 2。
3. **真实跨进程 RPC E2E**：新增测试专用 `rpc_probe` 可执行程序 + `test_rpc_e2e`，让 server 跑在独立进程、client 在测试进程，真实跨进程往返（Windows 命名管道 / POSIX Unix socket）。
4. **CI 落地**：新增 `e2e` job（Windows + Ubuntu 矩阵），只跑 `ctest -L e2e`，超时放宽。
5. **文档**：README 3.3 表格与测试清单同步更新。

## 3. 非目标（范围冻结，V3-6 不做）

- **不给 `app.exe` 增加任何测试专用子命令**：E2E 只用现有 `run` / `version` / `list-plugins` / `help`，避免污染生产 CLI。
- **不做 Windows 真 Ctrl-C / SIGTERM 信号 E2E**：需共享控制台进程组 + `GenerateConsoleCtrlEvent`，跨平台语义不一、极易 flaky。优雅停止的信号路径继续由 V3-5 的 `test_plugin_destroy`（进程内 `requestStop()`）覆盖；V3-6 E2E 只验证可同步判定的行为。
- **不新增第三方依赖**：复用已引入的 GoogleTest；`rpc_probe` 只用 foundation 现有 RPC 能力。
- **不补性能基准**：README 3.3 的「基准测试」属 `bench/`，不在 V3-6。
- **不重构现有测试内部逻辑**：只加标签 + 新增测试，不改既有断言。
- **不碰** Crashpad、热重载、插件清单 schema 演进（均属其他主题）。

## 4. 设计

### 4.1 CTest 标签分层

在 `tests/CMakeLists.txt` 顶部定义一个薄封装（30+ 处复用，非一次性抽象）：

```cmake
function(appfw_gtest target label)
  gtest_discover_tests(${target} PROPERTIES LABELS "${label}")
endfunction()
```

归类规则：

| 标签 | 用例 |
|---|---|
| `unit` | 纯进程内、无网络/无子进程的模块测试（现有绝大多数） |
| `integration` | 进程内多组件协作或本地回环网络：`test_network_lifecycle`、`test_rpc_transport`、`test_rpc_bus_bridge`、`test_websocket`、`test_http_core/stream/file/routing` |
| `e2e` | 真实子进程/外部客户端：`WebSocket.Smoke`（Node 客户端）、新增 `test_app_e2e`、`test_rpc_e2e` |

- `add_plugin_test()` 产物（`network.lifecycle`）用 `add_test` 注册，需补 `set_tests_properties(network.lifecycle PROPERTIES LABELS "integration")`。
- `WebSocket.Smoke` 已是 `add_test`，补 `set_tests_properties(WebSocket.Smoke PROPERTIES LABELS "e2e")`。
- 用法：`ctest -L unit` / `ctest -L integration` / `ctest -L e2e`；不带 `-L` 仍跑全量（保证无漏）。

### 4.2 真实子进程 E2E（`tests/test_app_e2e.cpp`）

- 链接：`foundation::foundation`（用 `runProcess`）+ `GTest::gtest_main`。
- 编译定义：`APPFW_APP_PATH="$<TARGET_FILE:app>"`；`add_dependencies(test_app_e2e app)`。
- 用 `runProcess` 同步启动子进程，断言 `exitCode` + `standardOutput/standardError`。

用例：

| 用例 | 命令 | 断言 |
|---|---|---|
| `AppE2E.VersionReportsApi2` | `app version` | stdout 含 `Plugin API version: 2`；退出 0 |
| `AppE2E.ListPluginsDoesNotLoad` | `app list-plugins` | stdout 含 `network` 且含 `(api 2)`；退出 0 |
| `AppE2E.RunExecutesFullLifecycle` | `app run`（默认立即退出） | stdout 依次含 `plugin loaded: *network_plugin` / `[network] plugin loaded` / `shutdown phase` / `destroy phase` / `plugins cleared`；退出 0 |
| `AppE2E.RejectsV1Manifest` | `app run`，临时目录放 network DLL + 改写 `network_plugin.json` 为 `api_version:1` | stderr/stdout 含 `api_version mismatch (manifest=1, host=2)`；不含 `[network] plugin loaded`；退出 0 |
| `AppE2E.UnknownCommandExits2` | `app bogus` | 退出 2 |

实现要点：
- `AppE2E.RejectsV1Manifest` 在临时目录写 `app.conf`（`plugin.dir=<tmp>`，用 `std::ofstream` 写出，天然无 BOM），拷贝 `$<TARGET_FILE:plugin_network>`（真实文件名 `libnetwork_plugin.dll` 或 `network_plugin.dll`）+ 自写 v1 清单；`runProcess` 设置 `workingDirectory=<tmp>`。
- 其余用例依赖编译期 `APPFW_DEFAULT_PLUGIN_DIR`（指向 `build/bin/plugins`），无需 `app.conf`。
- 注意：`app.exe` 同目录的 `libcore.dll` / `libfoundation.dll` 由 Windows DLL 搜索（exe 目录优先）或 CMake build-tree rpath 解析，无需额外设置。

### 4.3 真实跨进程 RPC E2E（`tests/rpc_probe.cpp` + `tests/test_rpc_e2e.cpp`）

**`rpc_probe`（测试专用可执行，链接 `foundation::foundation`，不链接 gtest）**：

```
rpc_probe server <endpoint> <readyFile>   # 起 server，注册 echo/add，start 后写 readyFile，收到 quit 方法后停止并退出 0
rpc_probe client <endpoint> <a> <b>       # 连接，call add{a,b}，打印结果，退出 0/非0
```

**`test_rpc_e2e`（gtest，`#ifdef APPFW_HAS_NLOHMANN` 门控）**：

1. 临时目录生成唯一 endpoint：`appfw::rpcEndpoint("rpc-e2e-" + appfw::newUuid())`。
2. **后台线程**用 `runProcess` 启动 `rpc_probe server`（timeout 15s），主线程轮询 `readyFile` 出现（≤5s）。
3. 主测试进程作为 client：`createRpcClient(ep)` → `call("add", {a,b})` → 断言结果为 `a+b`（server 在**另一个 OS 进程**，构成真实跨进程）。
4. `call("quit")` 让 server 优雅退出；join 后台线程；断言 server 退出 0。

- 桩构建（`APPFW_USE_NLOHMANN=OFF`）：整文件走 `#ifdef` 空实现，`rpc_probe` 与 `test_rpc_e2e` 不注册（与 `test_rpc_transport` 同策略）。

### 4.4 CI e2e job（`.github/workflows/ci.yml`）

新增独立 job（不改动现有两个 job 的覆盖）：

```yaml
  e2e:
    strategy:
      matrix:
        os: [windows-latest, ubuntu-latest]
    runs-on: ${{ matrix.os }}
    steps:
      - uses: actions/checkout@v4
        with: { fetch-depth: 0 }
      - name: Configure
        run: cmake -S . -B build-e2e -G Ninja -DCMAKE_BUILD_TYPE=Release
      - name: Build
        run: cmake --build build-e2e --parallel
      - name: E2E
        run: ctest --test-dir build-e2e -L e2e --output-on-failure --timeout 180
```

### 4.5 文件改动清单

新增：
- `cpp-env-bootstrap/tests/rpc_probe.cpp`
- `cpp-env-bootstrap/tests/test_app_e2e.cpp`
- `cpp-env-bootstrap/tests/test_rpc_e2e.cpp`

修改：
- `cpp-env-bootstrap/tests/CMakeLists.txt`：`appfw_gtest` 封装 + 现有用例打标签 + `network.lifecycle`/`WebSocket.Smoke` 的 `set_tests_properties` + 注册 `rpc_probe`/`test_app_e2e`/`test_rpc_e2e`（后者带守卫）。
- `cpp-env-bootstrap/.github/workflows/ci.yml`：新增 `e2e` job。
- `cpp-env-bootstrap/README.md`：3.3 表格改为「已补齐」、测试清单追加 3 项、补 `ctest -L` 用法。

## 5. 测试计划与验收标准

1. `build-all` 全量通过（现有 281 + 新增约 7～8 个 E2E 用例）。
2. `ctest -L unit` / `-L integration` / `-L e2e` 三者均可运行且通过；`ctest`（全量）仍 100% 通过。
3. 新增 E2E 连续 3 轮零 flaky（重点：跨进程 RPC 的 readyFile 轮询与 quit 收敛）。
4. `build-stub` 通过（`rpc_probe`/`test_rpc_e2e`/`test_app_e2e` 在 `APPFW_USE_NLOHMANN=OFF` 或 `BUILD_PLUGIN_NETWORK=OFF` 时不注册、不编译）。
5. `scripts/check-layers.ps1` 通过（新测试不得直接出现 `nlohmann::`，只用 `appfw::json` 封装）。
6. CI 配置静态校验（本地无法执行 GitHub Actions）：YAML 缩进/矩阵/命令正确。
7. 冒烟：`ctest -L e2e -N` 能列出新 E2E 用例；实际运行通过。

## 6. 决策确认（已确认，2026-12-04）

4 项全部采纳推荐方案：

1. **标签策略**：三层全标 —— 现有用例归 `unit`，网络/RPC/HTTP 归 `integration`，子进程/外部客户端归 `e2e`；不带 `-L` 仍跑全量。✅
2. **跨进程 RPC E2E**：纳入 `rpc_probe` + `test_rpc_e2e`（真实两进程）。✅
3. **CI 结构**：现有两 job 保持全量不动，新增独立 `e2e` job 只跑 `-L e2e`。✅
4. **rpc server 生命周期**：`quit` 方法优雅退出，断言 server 退出码 0。✅

状态：设计已确认，等待「开始实现」指令后再动代码。
