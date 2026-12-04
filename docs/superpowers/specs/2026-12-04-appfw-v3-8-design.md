# V3-8 设计规格：插件清单 schema 演进 + 一 DLL 多插件

- 版本：V3-8（已确认，待实现）
- 日期：2026-12-04
- 前置：V3-4（清单/拓扑排序/能力协议）、V3-5（destroy/优雅停止/foreground）、V3-6（测试分层）、V3-7（基准体系）已完成并推送
- 当前基线：`build-all` 287/287 通过（unit 211 / integration 69 / e2e 7），`build-stub` 184/184，`build-bench` 8/8，`check-layers` 通过

## 1. 背景与现状

本主题是 V3-4 与 V3-5 规格中**明确记录的已知限制**：

- V3-4 §1：「一个清单 = 一个插件……**一个 DLL 注册多个插件的场景 V3-4 不提供清单**（额外注册的插件按无依赖处理），记入已知限制。」
- V3-5 §3 非目标：「**不闭合 V3-4 的清单限制**（schema 演进、一 DLL 多插件清单）—— 属另一主题。」

实测现状（已核对代码）：

| 维度 | 现状 | 问题 |
|---|---|---|
| `schema_version` | 三份现存清单（network / alpha / beta）均写了 `"schema_version": 1`；`PluginManifest` 结构体**没有该字段**，`parsePluginManifest` 也**完全不读** | 文档承诺的 schema 版本没有任何运行时契约，未来改格式无从判断 |
| 清单 ↔ 插件 | `manifest_by_name[m.name] = m`，一个清单文件只产出一个 manifest | 一个 DLL 注册多个插件时，除首个匹配名外，其余插件拿不到 dependencies/provides/requires |
| DLL 多插件能力 | `LoadResult::plugin_names` 是 `std::vector<std::string>`，loader 侧早已支持一个 DLL 注册多个插件 | 清单侧与注册宏侧没跟上：`PLUGIN_REGISTER` 直接定义 `appfw_plugin_entry()`，**一个 DLL 只能用它注册一个插件** |
| `list-plugins` | 遍历目录下 `*.json`，每个文件打印一个插件 | 无法展示一个文件中的多个插件条目，也不显示 schema 版本 |
| CMake | `add_core_plugin` 复制 `<name>_plugin.json` | 复制逻辑本身可复用，但没有任何多插件样例 |

结论：loader 的运行时能力（一个 DLL 多插件）已存在，缺口集中在**清单格式/解析契约**与**注册宏**两侧。

## 2. 目标

1. **schema 版本化生效**：清单解析 `schema_version`，按策略校验（缺省/未知版本的行为见决策点 1）。
2. **一 DLL 多插件清单**：一个清单文件可声明一个插件（现状）或多个插件条目；宿主按条目建立 `name → manifest` 映射，供依赖排序、能力校验、交叉核对使用。
3. **一 DLL 多插件注册**：提供与多条目清单配套的注册方式（新宏或文档化手写入口，见决策点 3）。
4. **`list-plugins` 如实展示**：一个文件多条目分别列出，并显示 schema 版本。
5. **完全向后兼容**：现有单对象清单（network/alpha/beta）不需要修改；无清单插件仍可加载（按无依赖/无能力校验处理）。
6. **测试与文档**：解析单测、多插件 DLL 集成测试、`list-plugins` e2e 断言、README/project_memory 同步。

## 3. 非目标（范围冻结，V3-8 不做）

- **不做 schema v2 的字段扩展**（author/license/homepage/签名等）：V3-8 只建立「版本识别 + 多条目」契约。
- **不做插件签名/完整性校验**：属供应链安全，另开主题。
- **不做运行时热重载/热卸载**：项目硬约束（`project_memory.md` L49）「暂不提供运行时卸载/热重载公开 API」。
- **不改变 `api_version` / `kPluginApiVersion` 语义与编号**：本次不动 `IPlugin` ABI。
- **不把清单解析搬进 core**：解析契约仍在 foundation，core 只消费。
- **不新增第三方依赖**：复用 nlohmann（`APPFW_USE_NLOHMANN` 门控）。
- **不做依赖图导出/可视化**。

## 4. 设计

### 4.1 清单格式（v1 兼容 + 多条目）

**单对象（现状，保持不变）**：

```json
{
  "schema_version": 1,
  "name": "network",
  "version": "1.0.0",
  "api_version": 2,
  "description": "...",
  "dependencies": [],
  "provides": [],
  "requires": ["service:core.event_bus"]
}
```

**多条目（新增，推荐形态）**：根对象携带 `schema_version`，插件条目放在 `plugins` 数组：

```json
{
  "schema_version": 1,
  "plugins": [
    { "name": "multi_a", "version": "1.0.0", "api_version": 2 },
    { "name": "multi_b", "version": "1.0.0", "api_version": 2,
      "dependencies": ["multi_a"], "provides": [], "requires": [] }
  ]
}
```

约定：

- 文件名仍是 `<dll 词干>.json`（MinGW 去 `lib` 前缀的现有逻辑不变），与 DLL 同级。
- 单对象与 `plugins` 数组**二选一**；同时出现 → 解析错误（避免歧义）。
- `schema_version`：**缺省视为 1**；**仅支持 1**；显式非整数或 >1 → 整文件解析错误（`warn` + 该 DLL 不加载），避免用旧语义误读新格式。
- 数组内条目沿用 `PluginManifest` 全部字段，必填仍是 `name`/`version`。

### 4.2 解析 API（foundation）

```cpp
struct PluginManifestFile {
  int schema_version = 1;
  std::vector<PluginManifest> plugins;   // 单对象 → 1 条；多条目 → N 条
};

// 新 API：解析整份清单（单对象或 plugins 数组），返回文件级批次。
APPFW_API Result<PluginManifestFile> parsePluginManifestFile(const std::string& text);
APPFW_API Result<PluginManifestFile> loadPluginManifestFile(const std::string& path);

// 兼容保留：单条目语义，内部委托 file 版；条目数 != 1 时返回错误。
APPFW_API Result<PluginManifest> parsePluginManifest(const std::string& text);
APPFW_API Result<PluginManifest> loadPluginManifest(const std::string& path);
```

要点：

- `PluginManifest` 结构体字段不变（不引入 schema_version 到条目内，版本属于文件级）。
- 单条目校验失败（缺 name/version、空 name）→ 整文件错误（与现状一致）。
- 多条目中某条目缺必填字段 → **整文件错误**（不做部分成功，避免静默漏插件）。
- nlohmann 关闭时新 API 返回 `Error{"manifest parsing requires nlohmann json ..."}`，与现有桩一致，`-Werror` 干净。

### 4.3 扫描与加载流程改造（core/application.cpp）

`PluginCandidate` 由「可选单清单」改为「条目列表 + 文件级状态」：

```cpp
struct ManifestEntry {
  PluginManifest manifest;
  bool rejected = false;          // 条目级拒绝（api_version 不符等）
  std::string reject_reason;
};
struct PluginCandidate {
  std::string dll_path;
  std::string dll_name;
  int schema_version = 1;
  std::vector<ManifestEntry> manifests;   // 0..N
  bool rejected = false;                  // 整 DLL 拒绝（schema 不支持 / 文件解析失败且策略要求拒绝）
  std::string reject_reason;
  LoadResult load;
};
```

流程调整：

1. `scanCandidates`：读清单 → `loadPluginManifestFile` → 校验 schema → 对每个条目做 `api_version` 协商。粒度：**多条目清单按条目拒绝**（只跳过不兼容条目，同 DLL 其他插件照常）；**单条目清单保持整 DLL 拒绝**（与 V3-4/V3-5 行为一致）。
2. `manifest_by_name`：遍历所有候选的**所有**条目建立映射；同名冲突 → `warn`，后扫描者覆盖（与注册表覆盖行为一致）。
3. `provided` 能力集：汇总所有未被拒绝条目的 `provides`。
4. 交叉核对：DLL 加载成功后，用 `load.plugin_names` 与该文件声明的条目名集合比对——声明了但 DLL 未注册 / DLL 注册了但未声明，均 `warn`（不阻断，兼容手写入口/历史插件）。
5. 初始化阶段：`topo.order` 中命中「条目级 rejected」或「requires 未满足」的插件 → 跳过并记录原因；其余照常。

### 4.4 一 DLL 多插件注册

新增宏（`foundation/include/foundation/plugin_export.h`），不改变现有 `PLUGIN_REGISTER`：

```cpp
// 多插件 DLL 用法：
PLUGIN_ENTRY_BEGIN()
  PLUGIN_ENTRY_ADD(MultiA, "multi_a", "1.0.0")
  PLUGIN_ENTRY_ADD(MultiB, "multi_b", "1.0.0", "multi_a")
PLUGIN_ENTRY_END()
```

展开为单个 `extern "C" PLUGIN_ENTRY_API void appfw_plugin_entry()`，内部逐条 `registerFactory`。`PLUGIN_ENTRY_ADD` 的依赖为变参尾部，零依赖写法 `std::vector<std::string>{}` 在 `-Wpedantic -Werror` 下成立（与现有 `PLUGIN_REGISTER` 同思路）。

### 4.5 `list-plugins`

- 改为按文件读取 `PluginManifestFile`，逐条目打印；文件级解析/schema 错误打印 `[invalid manifest] <file>: <reason>`。
- 输出增加 schema 版本：`(schema 1)`；多条目文件在文件名与条目间给出对应关系（例如每条前缀 `file:` 或分组标题）。
- 保持现有断言兼容：`network` 行仍包含 `(api 2)`。
- 不加载 DLL（行为不变）。

### 4.6 CMake 与样例

- `add_core_plugin` 的清单复制逻辑无需改动：多插件 DLL 仍使用 `<name>_plugin.json`（内容为 `plugins` 数组）。
- 新增测试用假插件 DLL `multi_plugin`（一个 DLL 注册 2 个插件）+ `tests/multi_plugin.json`（数组清单）。
- 集成测试把 DLL + JSON 复制到临时目录，设置 `plugin.dir` 后 `runApplication`，断言两条目均初始化、依赖顺序正确、shutdown/destroy 逆序。

### 4.7 失败与冲突策略汇总

| 场景 | 行为 |
|---|---|
| 清单文件不存在 | 按无清单处理，插件照常加载（现状） |
| JSON 非法 / 条目缺必填字段 | 文件级错误：`warn`，按无清单处理（现状默认） |
| `schema_version` 缺省 | 视为 1，正常解析 |
| `schema_version` 非整数或 >1 | 整文件错误 → `warn` + 该 DLL 不加载（`rejected`） |
| 某条目 `api_version` 与宿主不符 | 多条目清单：仅拒绝该条目；单条目清单：整 DLL 拒绝 |
| 同名插件跨文件/跨条目 | `warn` + 后扫描者覆盖 |
| DLL 实际注册名与清单条目名不一致 | `warn`，不阻断 |
| `requires` 未满足 | 跳过该插件（现状），记录缺失能力 |

### 4.8 文件改动清单

新增：

- `cpp-env-bootstrap/tests/fake_plugins/multi_plugin.cpp`
- `cpp-env-bootstrap/tests/multi_plugin.json`
- `cpp-env-bootstrap/tests/test_plugin_multi.cpp`

修改：

- `cpp-env-bootstrap/foundation/include/foundation/plugin_manifest.h`（`PluginManifestFile` + 新 API）
- `cpp-env-bootstrap/foundation/src/plugin_manifest.cpp`（schema 解析/校验、单对象/数组分支）
- `cpp-env-bootstrap/foundation/include/foundation/plugin_export.h`（`PLUGIN_ENTRY_BEGIN/ADD/END`，随决策 3）
- `cpp-env-bootstrap/core/src/application.cpp`（scanCandidates、manifest_by_name、条目级拒绝、list-plugins）
- `cpp-env-bootstrap/tests/test_plugin_manifest.cpp`（schema / 多条目 / 互斥用例）
- `cpp-env-bootstrap/tests/test_app_e2e.cpp`（`list-plugins` 多条目与 `(schema 1)` 断言）
- `cpp-env-bootstrap/tests/CMakeLists.txt`（注册 `multi_plugin` 与 `test_plugin_multi`）
- `cpp-env-bootstrap/README.md`（§2.1.1 清单格式、schema、多插件宏、list-plugins 输出）

不改动：`PluginLoader` / `PluginRegistry` 的公开接口与 ABI、拓扑排序算法、EventBus/ServiceRegistry、V3-7 基准。

## 5. 测试计划与验收标准

1. `build-all`（nlohmann ON）：`test_plugin_manifest` 覆盖——单对象含 schema_version、缺省 schema、`plugins` 数组多条目、单对象与数组互斥、未知/非法 schema、条目缺字段；全部通过。
2. `test_plugin_multi`（integration）：真实多插件 DLL + 数组清单 → 两个插件均初始化，`multi_a` 先于 `multi_b`，shutdown/destroy 逆序；多条目中一个条目 `api_version` 不匹配时只跳过该条目、其余照常初始化；DLL 未注册的声明名/未声明的注册名产生 `warn` 且不崩溃。
3. `test_app_e2e`（e2e）：`list-plugins --plugin-dir <临时目录>` 输出同时包含两个条目名与 `(schema 1)`；现有 `network (api 2)` 断言保持通过。
4. `build-stub`（nlohmann OFF）：新增解析用例走 `#ifdef APPFW_HAS_NLOHMANN` 桩分支；`test_plugin_multi` 的清单驱动部分门控，DLL 注册宏本身零依赖可编译；`-Werror` 干净。
5. `check-layers` 通过（新增代码不把第三方头带进 core/tests/plugins）。
6. `build-bench` 8/8 不受影响（`BUILD_BENCHMARK` 默认 OFF）。
7. 现有 287/184 基线中受影响的用例全部通过；README 命令与描述可执行/一致。

## 6. 决策确认（已确认，2026-12-04）

用户选择：**A / A / A / A**

1. **schema_version 缺省与未知版本处理**：**A 缺省=1，未知拒绝** —— 缺省视为 1；仅支持 1；显式非整数或 >1 → 整文件错误、该 DLL 不加载。✅
2. **多条目清单载体格式**：**A 根对象 + `plugins` 数组** —— 单对象旧格式继续支持；两者同时出现报错；schema 版本在文件级携带。✅
3. **一 DLL 多插件注册方式**：**A 新增多插件宏** —— `PLUGIN_ENTRY_BEGIN()` / `PLUGIN_ENTRY_ADD(Class,"name","ver",deps...)` / `PLUGIN_ENTRY_END()`；现有 `PLUGIN_REGISTER` 不变。✅
4. **`api_version` 版本协商粒度**：**A 多条目按条目** —— 多条目清单只跳过不兼容条目；单条目清单保持整 DLL 拒绝（向后兼容）。✅

状态：设计已确认，等待「批准，开始实现」指令后再动代码。
