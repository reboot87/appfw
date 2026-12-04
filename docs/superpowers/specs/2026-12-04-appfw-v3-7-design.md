# V3-7 设计规格：基准测试体系化（性能回归防护）

- 版本：V3-7（已确认，待实现）
- 日期：2026-12-04
- 前置：V3-4（CLI/依赖排序/外部清单）、V3-5（destroy/优雅停止/foreground）、V3-6（unit/integration/e2e 三层测试基础设施）已完成并推送
- 当前基线：`build-all` 287/287 通过（unit 211 / integration 69 / e2e 7），`build-stub` 184/184 通过，`check-layers` 通过

## 1. 背景与现状

README §3.3 分层表最后一行是「基准测试 — 待补（Google Benchmark）」，但实际**框架已存在、却从未被体系化**。盘点：

| 维度 | 现状（实测） | 问题 |
|---|---|---|
| 框架 | `bench/CMakeLists.txt` 已用 FetchContent 固定 Google Benchmark v1.8.3；顶层有 `option(BUILD_BENCHMARK ... OFF)` 与 `add_subdirectory(bench)` | 路径存在但不在任何验收脚本/文档中，等于「休眠代码」 |
| 可构建性 | `build-bench`（Release, MinGW g++ 13.2, `BUILD_TESTING=OFF`）已产出 `bin/bench_event_bus.exe`（752 KB） | 仅此一次手工构建，无脚本、无 CI 复现 |
| 覆盖面 | 只有 `bench/bench_event_bus.cpp`：6 个 EventBus 基准（publish / flush / 多 handler / 多 topic / 并发 / handler work） | TTL-LRU、JSON-RPC 分发、任务队列/线程池、KV/SQLite 等热路径**零基线** |
| CTest | 未注册任何 `benchmark` 用例；V3-6 只有 unit/integration/e2e 三类标签 | `ctest -L benchmark` 不存在，基准游离于测试体系外 |
| CI | `.github/workflows/ci.yml` 只有 `build-test` / `sanitize` / `e2e` | 无 benchmark job，性能退化无人发现 |
| 基线管理 | 无 `--benchmark_format=json` 落盘、无历史结果、无对比手段 | 跑完即丢，无法判断「这次比上次慢了多少」 |
| 文档 | README §3.3 仍写「待补」；§3.1 测试清单无 bench 条目；无任何 `BUILD_BENCHMARK` 用法说明 | 新人不知道基准存在、怎么跑 |

实测可用性（本次调研）：

```
BM_Publish_NoHandler   329 ns   1562 ns   10000 iterations   items_per_second=640k/s
BENCH_EXIT=0
```

已有可复用基础：
- Google Benchmark 已通过 FetchContent 引入并 pin v1.8.3，`BENCHMARK_ENABLE_TESTING` / `BENCHMARK_INSTALL` 已关闭。
- `bench/CMakeLists.txt` 已有「独立 build 目录 + Release + 关闭测试」的推荐用法注释。
- `check-layers.ps1` 规则 2 只扫描 `core` / `plugins` / `tests` / `include`，**不扫描 `bench/`**；且 `<benchmark/benchmark.h>` 与 gtest 同属测试工具链，不会被误判。

## 2. 目标

1. **扩展覆盖面**：在现有 EventBus 之外，为 foundation 的 7 条核心热路径补充基准（TTL-LRU / TaskQueue+ThreadPool / JsonRpcDispatcher / RPC NDJSON 编解码 / KV / crypto / compression，见 4.2）。
2. **纳入 CTest 分层**：新增第四类标签 `benchmark`，使 `ctest -L benchmark` 可单独运行（默认 `BUILD_BENCHMARK=OFF`，普通 `ctest` 不受影响）。
3. **基线可留存**：基准以 JSON 格式落盘（`--benchmark_format=json --benchmark_out=...`），供人工/工具对比（策略见决策点 2）。
4. **CI 落地**：新增独立 benchmark job（形式见决策点 3），保证基准至少在一种干净环境中可构建、可运行、可归档。
5. **文档与验收**：README §3.1 / §3.3 补齐，写清构建、运行、取基线、对比的完整命令。

## 3. 非目标（范围冻结，V3-7 不做）

- **不做性能优化本身**：V3-7 只建立「测量 + 回归防护」。若基准暴露热点，另开版本优化，不在本版顺手改生产代码。
- **不新增除 Google Benchmark 外的第三方依赖**：复用已 pin 的 v1.8.3。
- **不做跨机器绝对性能结论**：只记录同机/同 CI runner 的相对基线；不同硬件数值不可比。
- **不做内存/分配次数基准**：Google Benchmark 只测时间；内存剖析（heaptrack/Valgrind Massif）不在本版。
- **不改 foundation/core/插件生产代码的接口或 ABI**：基准只调用现有公共 API。
- **不把基准塞进默认全量 `ctest`**：`BUILD_BENCHMARK` 默认 OFF；即使开启，基准也通过 `benchmark` 标签显式选择。
- **不碰** Crashpad 替换、热重载、插件清单 schema 演进（均属其他主题）。

## 4. 设计

### 4.1 目录与目标组织

沿用现有 `bench/` 目录，按「一个模块一个可执行文件」拆分（便于 `--benchmark_filter` 局部运行与并行构建）：

```
bench/
  CMakeLists.txt          # 现有，改为：FetchContent benchmark + 定义 appfw_benchmark() 封装
  bench_event_bus.cpp     # 现有，保持
  bench_ttl_cache.cpp     # 新增
  bench_task_queue.cpp    # 新增（TaskQueue + ThreadPool）
  bench_json_rpc.cpp      # 新增（已解析 json 的 dispatcher 分发）
  bench_rpc_codec.cpp     # 新增（NDJSON 文本 handle：parse→dispatch→dump）
  bench_kv_store.cpp      # 新增（内存后端 + SQLite 后端）
  bench_crypto.cpp        # 新增（SHA-256 / HMAC / AES-GCM）
  bench_compression.cpp   # 新增（gzip 压缩/解压）
```

`bench/CMakeLists.txt` 增加薄封装（8 处复用，属必要抽象）：

```cmake
function(appfw_benchmark name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE
    foundation::foundation project_options project_sanitizers benchmark::benchmark)
  add_test(NAME ${name} COMMAND ${name}
    --benchmark_min_time=0.05s --benchmark_repetitions=1
    --benchmark_out=${CMAKE_BINARY_DIR}/bench-results/${name}.json
    --benchmark_out_format=json)
  set_tests_properties(${name} PROPERTIES LABELS "benchmark" TIMEOUT 300)
endfunction()
```

要点：
- 每个基准独立 exe，避免单一巨型二进制的链接耦合与过滤不便。
- CTest 注册时用**短 `min_time`**（0.05s）保证 `ctest -L benchmark` 总时长可控；人工跑可自行加 `--benchmark_repetitions=5`。
- `BUILD_BENCHMARK=OFF`（默认）时 `add_subdirectory(bench)` 不执行，普通 `ctest` 完全不感知基准。
- **必须修正顶层 `enable_testing()` 的启用条件**：当前只在 `if(BUILD_TESTING)` 内调用，而 benchmark 构建惯例是 `BUILD_TESTING=OFF`。若不改，`add_test` 不会在构建树根生成 `CTestTestfile.cmake`，`ctest --test-dir build-bench -L benchmark` 将列出 0 个用例。改为：

```cmake
if(BUILD_TESTING OR BUILD_BENCHMARK)
  enable_testing()
endif()
```

  该改动只影响测试目录的生成，不改变任何构建产物；`BUILD_BENCHMARK=OFF` 时行为与现状完全一致。

### 4.2 模块 → API → 守卫 对照（已核实公共头）

| 文件 | 被测 API（公共头） | 基准要点 | CMake 守卫 |
|---|---|---|---|
| `bench_event_bus` | `foundation/event_bus.h` | 保持现有 6 个用例 | 无 |
| `bench_ttl_cache` | `foundation/ttl_cache.h`（header-only 模板） | 命中/未命中/过期/容量淘汰；读多写少扫参 | 无（零依赖） |
| `bench_task_queue` | `foundation/task_queue.h` + `thread_pool.h` | push/pop 吞吐、空任务 vs 轻任务、`submit` 往返、并发生产者扫参 | 无 |
| `bench_json_rpc` | `foundation/json_rpc.h` → `handleMessage(json)` | 已解析 json 的纯分发开销；单/多方法、参数规模扫参 | `if(APPFW_USE_NLOHMANN)` |
| `bench_rpc_codec` | `foundation/json_rpc.h` → `handle(std::string)` | NDJSON 文本 parse→dispatch→dump 全链路（线上真实成本） | `if(APPFW_USE_NLOHMANN)` |
| `bench_kv_store` | `foundation/kv_store.h` | `createMemoryKvStore` 始终测；`put/get/contains/list`；SQLite 后端条件测 | 内存部分无守卫；SQLite 部分 `if(APPFW_USE_SQLITE)` |
| `bench_crypto` | `foundation/crypto.h` | `sha256` / `hmacSha256` / `aesGcmEncrypt`+`aesGcmDecrypt`，数据规模扫参 | `if(APPFW_USE_MBEDTLS)`（关闭时函数为桩，跑无意义） |
| `bench_compression` | `foundation/compression.h` | `gzipCompress` / `gzipDecompress`，可压缩/不可压缩数据规模扫参 | `if(APPFW_USE_ZLIB)` |

设计原则：
- 只调用 foundation 公共 API，不 include 任何第三方头（除 `<benchmark/benchmark.h>`，属测试工具链，`check-layers` 规则 2 不扫 `bench/`）。
- 每个基准覆盖「真实使用形态」而非微语法。
- 避免基准自身开销主导：payload 预构造，`benchmark::DoNotOptimize` 防止结果被优化掉，周期性 flush/drain 防 OOM（沿用 EventBus 基准既有做法）。
- 守卫用顶层 CMake 选项变量（`APPFW_USE_*`）决定**是否注册目标**，而不是靠 `#ifdef` 留下空基准；这样 `-L benchmark` 列表与真实覆盖一致。

### 4.3 基线留存（决策点 2）

推荐做法：

```bash
# 取基线（Release）——一次 ctest 同时得到控制台结果与 JSON 落盘
cmake -S . -B build-bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DBUILD_BENCHMARK=ON
cmake --build build-bench --parallel
ctest --test-dir build-bench -L benchmark --output-on-failure
# → build-bench/bench-results/bench_*.json

# 与上次对比（人工）
diff <(jq -r '.benchmarks[]|"\(.name) \(.real_time)"' old/bench_ttl_cache.json) \
     <(jq -r '.benchmarks[]|"\(.name) \(.real_time)"' build-bench/bench-results/bench_ttl_cache.json)
```

不做自动阈值失败的原因：CI runner 与本地硬件抖动可达数倍，阈值判定会制造 flaky。基线以 artifact 形式留存，退化靠人审。

### 4.4 CI（决策点 3）

推荐：新增独立 `benchmark` job，非阻塞：

```yaml
  benchmark:
    runs-on: ubuntu-latest
    continue-on-error: true          # 性能波动不阻塞合并
    steps:
      - uses: actions/checkout@v4
        with: { fetch-depth: 0 }
      - name: Configure
        run: cmake -S . -B build-bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DBUILD_BENCHMARK=ON
      - name: Build
        run: cmake --build build-bench --parallel
      - name: Run
        run: ctest --test-dir build-bench -L benchmark --output-on-failure
      - uses: actions/upload-artifact@v4
        with:
          name: benchmark-json
          path: build-bench/bench-results/*.json
```

### 4.5 文件改动清单

新增：
- `cpp-env-bootstrap/bench/bench_ttl_cache.cpp`
- `cpp-env-bootstrap/bench/bench_task_queue.cpp`
- `cpp-env-bootstrap/bench/bench_json_rpc.cpp`
- `cpp-env-bootstrap/bench/bench_rpc_codec.cpp`
- `cpp-env-bootstrap/bench/bench_kv_store.cpp`
- `cpp-env-bootstrap/bench/bench_crypto.cpp`
- `cpp-env-bootstrap/bench/bench_compression.cpp`

修改：
- `cpp-env-bootstrap/bench/CMakeLists.txt`：`appfw_benchmark()` 封装 + 按 `APPFW_USE_*` 开关注册 + `benchmark` 标签 + JSON 落盘。
- `cpp-env-bootstrap/CMakeLists.txt`：`enable_testing()` 条件改为 `if(BUILD_TESTING OR BUILD_BENCHMARK)`（否则 `BUILD_TESTING=OFF` 时 `ctest -L benchmark` 列不到用例）。
- `cpp-env-bootstrap/.github/workflows/ci.yml`：新增非阻塞 `benchmark` job + artifact 上传。
- `cpp-env-bootstrap/README.md`：§3.3 基准测试改为 ✅、§3.1 增补基准清单、新增构建/运行/基线用法。

## 5. 测试计划与验收标准

1. `build-bench`（`BUILD_BENCHMARK=ON`，Release，MinGW GCC 13.2）全量构建成功，产出 8 个 bench 可执行文件（EventBus + 7 个新增）。
2. `ctest --test-dir build-bench -L benchmark` 列出并跑通 8 个用例（依赖 §4.1 的 `enable_testing()` 修正）；`build-bench/bench-results/` 下生成 8 个 JSON。
3. 每个新基准连续 3 轮运行无崩溃、无断言失败（不设性能阈值）。
4. `build-all` 与 `build-stub` 不受影响（`BUILD_BENCHMARK` 默认 OFF，两套构建数量与 V3-6 基线一致：287 / 184；`enable_testing()` 改动不新增用例）。
5. `scripts/check-layers.ps1` 通过（bench 不在扫描范围，但新增代码不得把第三方头带进 `tests/core/plugins`）。
6. 文档命令逐条可执行：从零 `build-bench` → `ctest -L benchmark` → JSON 生成 → 能读取 `.benchmarks[].real_time` 字段。
7. CI YAML 静态校验（本地无法跑 GitHub Actions）：缩进、`continue-on-error`、`-L benchmark`、artifact 路径正确。

## 6. 决策确认（已确认，2026-12-04）

用户选择：**B / A / A / A**

1. **首批覆盖面**：**B 全量 7 模块** —— TTL-LRU、TaskQueue/ThreadPool、JsonRpcDispatcher 分发、RPC NDJSON 编解码、KV（内存+SQLite）、crypto、compression。✅
2. **基线策略**：**A JSON 落盘 + 人工对比**，不做自动阈值失败（避免硬件抖动 flaky）。✅
3. **CI 形式**：**A 独立 `benchmark` job**（ubuntu-latest、Release、`continue-on-error: true`、上传 JSON artifact），与主流水线隔离。✅
4. **CTest 注册**：**A 注册 `benchmark` 标签**，CTest 调用用短 `min_time`（0.05s）；默认 `BUILD_BENCHMARK=OFF`，普通 `ctest` 不受影响。✅

状态：设计已确认，等待「开始实现」指令后再动代码。
