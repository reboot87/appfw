# appfw V3-4 设计：CLI 子命令框架 + 插件依赖排序 + 外部清单/能力协议

- 日期：2026-12-04
- 状态：已批准（chat 确认）
- 范围：方案 B —— 外部清单 + 能力校验

## 背景与缺口

`cpp-plugin-architecture.md` 规定的插件生命周期为：扫描 → 读元数据 → 版本协商 → 拓扑排序（按 dependencies）→ dlopen → initialize。当前实现偏离此约定：

1. **CLI 缺失**：`core/src/main.cpp` 中 `(void)argc; (void)argv;`，无任何命令行解析、无子命令。
2. **依赖已声明但未使用**：`PluginInfo::dependencies` 字段存在，但 `registerFactory` 注册时不携带依赖，`Application::run()` 用 `PluginRegistry::names()`（字母序）初始化，**无拓扑排序**。
3. **无清单/能力协议**：`PluginInfo` 仅有 `{name, version, dependencies}`，无 `provides`/`requires`/`description`/`api_version`，宿主无法在 `LoadLibrary` 前获知元数据。

## 目标

- 闭合架构文档的生命周期约定：注册时携带依赖 → 拓扑排序初始化。
- 引入外部 JSON 清单，使宿主可在不加载 DLL 的情况下读元数据（版本协商、`list-plugins`）。
- 提供 `provides`/`requires` 能力校验：初始化前验证依赖能力已满足。
- 提供 CLI 子命令框架与内置命令 `run`/`version`/`list-plugins`/`help`。
- 不破坏现有行为：`app.exe` 无参数 = `run`；无清单的旧插件仍可加载。

## 1. 清单文件格式与发现

**位置/命名**：与 DLL 同目录、同词干。`bin/plugins/network_plugin.dll` → `bin/plugins/network_plugin.json`。

**Schema**（V3-4 固定，不做版本演进）：

```json
{
  "schema_version": 1,
  "name": "network",
  "version": "1.0.0",
  "api_version": 1,
  "description": "HTTP/WebSocket client demo plugin",
  "dependencies": [],
  "provides": [],
  "requires": ["service:core.event_bus"]
}
```

字段语义：
- `name`（必填）：插件名，须与代码注册名一致（加载后交叉核对，不一致仅 warn）。
- `version`（必填）：插件版本。
- `api_version`（可选）：插件所需的宿主插件 API 版本。声明且与宿主 `APPFW_PLUGIN_API_VERSION` 不一致 → **拒绝加载**（不 LoadLibrary），记录原因。未声明 → 接受。
- `description`（可选）：人类可读描述。
- `dependencies`（可选）：依赖的其他插件名，用于排序。
- `provides`/`requires`（可选）：不透明能力字符串，约定 `kind:name`（如 `service:core.event_bus`、`rpc:bus.publish`、`event:app.ready`）；宿主只做集合成员判断，不解析 kind。

一个清单 = 一个插件（匹配 `<name>_plugin` 的 1:1 命名约定）。**一个 DLL 注册多个插件的场景 V3-4 不提供清单**（额外注册的插件按无依赖处理），记入已知限制。

清单缺失/解析失败 → 插件仍可加载（向后兼容），但无依赖排序保证、无能力校验，按"无依赖"处理。

## 2. 代码内依赖声明 + 拓扑排序

### 2.1 registerFactory 携带依赖

```cpp
void registerFactory(const std::string& name, const std::string& version,
                     std::vector<std::string> dependencies, PluginFactory factory);
```

注册表新增 `deps_` 映射（name → dependencies）。依赖在注册时（`appfw_plugin_entry` 调用期）即已知，早于 `create()`/`initialize()`，可用于排序。

`PLUGIN_REGISTER` 变参化：

```cpp
PLUGIN_REGISTER(NetworkPlugin, "network", "1.0.0")              // 无依赖
PLUGIN_REGISTER(Foo, "foo", "1.0.0", "bar", "baz")             // 依赖 bar、baz
```

`__VA_ARGS__` 展开为 `std::vector<std::string>{...}`。**现有零参调用无需改动即可编译**（空变参 → 空 vector）。

`names()`（字母序）保持不变，避免破坏现有调用方。

### 2.2 拓扑排序接口

```cpp
struct TopologyOrder {
  std::vector<std::string> order;                          // 可安全初始化的顺序
  std::vector<std::pair<std::string, std::string>> skipped; // {name, 原因}
};
TopologyOrder topologicalOrder() const;
```

算法：Kahn。同层节点**字母序**打破平局 → 确定性输出。
- 依赖缺失 / 成环 → 节点进入 `skipped`（不崩溃），原因写明 `"missing dep: X"` 或 `"cycle: a→b→a"`。
- `skipped` 中的插件不进入 `order`，不会被初始化。

## 3. 能力校验（provides / requires）

- 读取所有清单后构建全局 `provided` 集合 = 全部清单 `provides` ∪ 内置能力。
- 内置能力（宿主始终提供）：`service:core.event_bus`（EventBus 始终注册）。
- 拓扑排序后、初始化前：对每个插件，若其清单 `requires` 存在未命中项 → 跳过该插件并记录，不崩溃。
- 无清单的插件无 `requires` → 永不被能力校验拦截。

## 4. CLI 子命令框架

**位置**：core 层（需访问 PluginLoader / Application）。新增 `include/core/cli.h` + `core/src/cli.cpp`。

```cpp
using CliCommand = std::function<int(const std::vector<std::string>& args, appfw::ILogger&)>;

class CORE_API CliApp {
public:
  void registerCommand(std::string name, std::string help, CliCommand fn);
  int run(int argc, char** argv, appfw::ILogger& logger);
};
```

**内置子命令**（core 注册）：

| 命令 | 行为 |
|---|---|
| `run`（默认） | 现有完整生命周期；**无参数 = `run`，行为不变** |
| `version` | 打印 `App v<version> (<commit>)` + plugin API version |
| `list-plugins` | 扫描插件目录的 `*.json`，**不加载 DLL**，打印表格（name/version/api/deps/provides/requires/状态）；支持 `--plugin-dir <dir>` |
| `help` | 列出子命令；`-h`/`--help` 同 |

未知子命令 → 打印错误 + help，退出码 2。`runApplication` 签名改为接收 `argc, argv`（`main` 已持有，当前被 `(void)` 丢弃）。

## 5. 生命周期改动（Application::run）

```
扫描插件目录
  ↓
对每个 DLL：读同级清单（若有）→ api_version 协商（不符→标记 rejected，跳过 LoadLibrary）
  ↓
加载全部未拒绝 DLL（现有 loadFromDirectory）
  ↓
registry.topologicalOrder()（按 registerFactory 携带的依赖）
  ↓
构建全局 provided 能力集；过滤 requires 不满足的插件
  ↓
按 topo 序 create + initialize（create 后交叉核对清单 name/version/deps 与 info()，不一致→warn）
  ↓
shutdown：逆初始化顺序（修复当前正向 shutdown 的潜在依赖悬空）
  ↓
清理（现有）
```

## 6. CMake

`cmake/Plugin.cmake` 的 `add_core_plugin`：若插件源码目录存在 `<name>_plugin.json`，复制到 `${CMAKE_BINARY_DIR}/bin/plugins/` 与 DLL 同目录。为 network 插件新增 `plugins/network/network_plugin.json`。

## 7. 测试

- `test_plugin_manifest.cpp`（链 foundation）：清单解析（合法/缺字段/非法 JSON/api_version 不匹配）。
- `test_plugin_ordering.cpp`（链 foundation）：`topologicalOrder()` 的正序、缺失依赖、成环、字母序平局。
- `test_cli.cpp`（链 core）：子命令分发、默认 run、未知命令、help。
- 1 个集成测试：2~3 个带清单的 fake 插件 DLL 声明依赖 → 加载后断言初始化顺序。

## 8. stub 构建约束（APPFW_HAS_NLOHMANN OFF）

清单解析用 `appfw::json` → `#ifdef APPFW_HAS_NLOHMANN` 门控；关闭时 parser 返回错误、`list-plugins` 打印 "manifest support disabled"，必须 `-Werror` 干净编译。沿用 V3-3 经验：跨 `#ifdef` 分支不用的参数在函数顶部 `(void)` 转换。拓扑排序与 CLI 纯 std → 始终编译。

## 9. 落地边界（范围冻结）

**新建**：
- `foundation/include/foundation/plugin_manifest.h`
- `foundation/src/plugin_manifest.cpp`
- `include/core/cli.h`
- `core/src/cli.cpp`
- `plugins/network/network_plugin.json`
- 测试：`test_plugin_manifest.cpp` / `test_plugin_ordering.cpp` / `test_cli.cpp` + 集成测试

**修改**：
- `foundation/include/foundation/plugin.h`
- `foundation/src/plugin_manager.cpp`
- `foundation/include/foundation/plugin_export.h`
- `plugins/network/network_plugin.cpp`（仅 PLUGIN_REGISTER，空依赖无需改）
- `include/core/application.h`
- `core/src/application.cpp`
- `core/src/main.cpp`
- `cmake/Plugin.cmake`
- 根 `CMakeLists.txt`
- `foundation/CMakeLists.txt`
- `tests/CMakeLists.txt`
- `README.md`

**不改动**：全部 V3-3 RPC 文件、event_bus、crypto、sql、http 等；**不改变 `appfw_plugin_entry` 的 ABI 签名**（仍是 `extern "C" void()`，依赖通过 registerFactory 参数传递）；不引入新第三方依赖。

## 验收标准

- build-all（`-Wall -Wextra -Wpedantic -Werror`，serial `--parallel 1`）编译通过。
- build-all ctest 全绿（含新增测试）；新测试 3 轮零 flaky。
- build-stub（全部 feature OFF）编译通过且测试绿。
- `check-layers.ps1` 通过。
- `app.exe` 无参数退出 0（= run）；`app.exe version`、`app.exe list-plugins`、`app.exe help` 正常。
- 无清单的 network 插件仍正常加载初始化（向后兼容）。
