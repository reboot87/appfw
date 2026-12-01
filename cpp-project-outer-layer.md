# 插件化项目的外层设施：构建、测试、崩溃检查

> 这三项不属于任何插件，而是覆盖整个项目的"外层工程设施"。
> 它们不实现业务功能，但决定项目能不能稳定构建、放心改动、线上可查。

---

## 0. 外层设施定位

```
┌──────────────────────────────────────────────────────────┐
│  外层设施：构建系统 / 测试体系 / 崩溃检查                 │
│  （横跨所有插件，不属于任何单一插件）                      │
├──────────────────────────────────────────────────────────┤
│  业务插件 / UI 插件 / 通信插件 / 基础服务插件             │
├──────────────────────────────────────────────────────────┤
│  core.dll                                                │
└──────────────────────────────────────────────────────────┘
```

三者分工：
- **构建**：保证代码能一致、可重现地产出
- **测试**：保证改动不破坏已有行为
- **崩溃检查**：保证线上出问题能定位

---

## 1. 构建系统

### 1.1 目录组织（与插件划分对应）

```
project/
├── CMakeLists.txt              # 顶层：全局选项 + 添加子目录
├── cmake/
│   ├── CompilerOptions.cmake   # 统一编译选项
│   ├── Sanitizers.cmake        # sanitizer 开关
│   └── Plugin.cmake            # 插件注册辅助函数
├── include/core/               # 公开头文件
├── core/                       # core.dll 源码
├── plugins/
│   ├── network/
│   ├── serialization/
│   ├── ui/
│   └── ...
├── tests/                      # 测试（与插件对应）
├── tools/                      # 构建/生成工具
└── third_party/                # 第三方依赖
```

### 1.2 顶层 CMake 骨架

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyApp VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(cmake/CompilerOptions.cmake)
include(cmake/Sanitizers.cmake)
include(cmake/Plugin.cmake)

# 统一输出到同一目录，便于插件加载和测试发现
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_subdirectory(core)

# 用选项控制哪些插件参与构建
option(BUILD_PLUGIN_NETWORK "Build network plugin" ON)
option(BUILD_PLUGIN_UI "Build UI plugin" ON)
if(BUILD_PLUGIN_NETWORK)
  add_subdirectory(plugins/network)
endif()
if(BUILD_PLUGIN_UI)
  add_subdirectory(plugins/ui)
endif()

enable_testing()
add_subdirectory(tests)
```

### 1.3 统一编译选项（CompilerOptions.cmake）

```cmake
add_library(project_options INTERFACE)
target_compile_features(project_options INTERFACE cxx_std_20)

if(MSVC)
  target_compile_options(project_options INTERFACE /W4 /WX /permissive- /EHsc)
  # CRT 统一：所有目标必须 /MD（Release）或 /MDd（Debug），不要混
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
else()
  target_compile_options(project_options INTERFACE
    -Wall -Wextra -Wpedantic -Werror
    -fvisibility=hidden)
endif()

# 整合成一个接口库，所有 target 链接它即可
add_library(project_warnings ALIAS project_options)
```

**关键点**：编译选项集中在一个地方，保证 core 和所有插件完全一致——这既避免 ABI 隐患，也保证警告标准统一。

### 1.4 插件注册辅助（Plugin.cmake）

把重复的插件 CMake 代码封装成函数：

```cmake
function(add_core_plugin name)
  add_library(plugin_${name} SHARED ${ARGN})
  target_link_libraries(plugin_${name} PRIVATE core project_options)
  set_target_properties(plugin_${name} PROPERTIES
    OUTPUT_NAME "${name}_plugin"
    CXX_VISIBILITY_PRESET hidden)
  # 插件统一放到 bin/plugins/，便于运行时扫描
  set_target_properties(plugin_${name} PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/plugins"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/plugins")
endfunction()
```

插件目录只需一行：

```cmake
# plugins/network/CMakeLists.txt
add_core_plugin(network src/network_plugin.cpp src/http_client.cpp)
```

### 1.5 依赖管理

- `FetchContent` 把第三方库拉进同一次构建（避免版本漂移）
- 或 vcpkg / Conan 做集中依赖管理
- **锁定版本**：commit hash 或精确版本号，不用 floating tag
- 重依赖（OpenSSL/ffmpeg）只链接到对应插件，不进 core

### 1.6 构建产物

- 调试符号单独产出（PDB / `.debug` 文件），Release 二进制剥离符号
- 符号文件归档保留——崩溃分析必需（见第 3 节）
- 构建产物打版本号 + git commit hash（便于追溯）

---

## 2. 测试体系

### 2.1 测试分层（与插件结构对应）

| 层级 | 测什么 | 放哪 |
|---|---|---|
| **单元测试** | 单个类/函数的契约 | `tests/unit/<模块>/` |
| **插件测试** | 单个插件的 initialize/shutdown 与对外接口 | `tests/plugins/<插件名>/` |
| **集成测试** | 多个插件通过服务注册表协作 | `tests/integration/` |
| **端到端测试** | 完整启动流程 + 业务场景 | `tests/e2e/` |
| **基准测试** | 性能回归防护 | `tests/benchmark/` |

### 2.2 构建时注册测试

```cmake
# tests/CMakeLists.txt
include(GoogleTest)

function(add_unit_test name)
  add_executable(test_${name} ${ARGN})
  target_link_libraries(test_${name} PRIVATE
    core project_options GTest::gtest_main)
  gtest_discover_tests(test_${name})
endfunction()

add_unit_test(core_service_registry test_service_registry.cpp)
add_unit_test(core_event_bus test_event_bus.cpp)

# 插件测试：额外链接被测插件
function(add_plugin_test plugin name)
  add_executable(test_${plugin}_${name} ${ARGN})
  target_link_libraries(test_${plugin}_${name} PRIVATE
    core plugin_${plugin} project_options GTest::gtest_main)
  gtest_discover_tests(test_${plugin}_${name})
endfunction()

add_plugin_test(network lifecycle test_network_lifecycle.cpp)
```

### 2.3 插件测试的特别注意点

**测生命周期**：每个插件都要测 `initialize` 和 `shutdown` 的可重复性、失败路径、资源释放。

```cpp
TEST(NetworkPlugin, Lifecycle) {
  ServiceRegistry registry;
  registry.registerService<ILogger>("core.logger", std::make_unique<MockLogger>());

  auto plugin = createNetworkPlugin();
  ASSERT_TRUE(plugin->initialize(registry));
  EXPECT_NE(registry.acquire<IHttpClient>("plugin.http_client"), nullptr);
  plugin->shutdown();
  // 验证：服务已释放、线程已停止、无资源泄漏
}
```

**测服务依赖缺失**：不注册 `core.logger` 时，`initialize` 应返回 false 而不是崩溃。

**测插件隔离**：禁用某插件后，其他插件仍可初始化——这就是前面讲的"禁用测试"在测试体系里的落地。

### 2.4 测试替身（Mock）

- 用 `MockLogger`、`MockConfig` 注入服务注册表，避免测试依赖真实基础设施
- 接口设计时就考虑可替换性（依赖注入的价值在这里体现）

### 2.5 测试覆盖的优先级

1. **核心基础设施**：服务注册表、事件总线、插件管理器（错的代价最大）
2. **插件生命周期**：initialize/shutdown（最容易出资源问题）
3. **边界与错误路径**：空输入、依赖缺失、超时
4. **业务核心逻辑**
5. UI 和表现层（优先级最低，可用快照测试）

### 2.6 运行时检查作为测试的补充

测试覆盖不到的用 sanitizer 补：

```cmake
# cmake/Sanitizers.cmake
option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)

# 在 CI 里单独跑一遍 sanitizer 构建
# cmake -B build-asan -DENABLE_ASAN=ON -DCMAKE_BUILD_TYPE=Debug
```

- **ASan**：UAF、越界、泄漏（配合第 3 节的崩溃检查）
- **UBSan**：未定义行为
- **TSan**：数据竞争（插件多线程场景必跑）

---

## 3. 崩溃检查

### 3.1 两个层面，不要混淆

| 层面 | 工具 | 什么时候用 |
|---|---|---|
| **开发/测试期** | ASan / UBSan / TSan / Valgrind | 主动发现内存和并发错误 |
| **线上** | crashpad / breakpad + 符号服务器 | 崩溃后收集堆栈，事后分析 |

### 3.2 开发期：Sanitizer 集成

在 CI 里跑独立的 sanitizer 构建（见 2.6），每次提交都检查。这是**最便宜的崩溃预防**——比线上崩溃后再分析成本低一个数量级。

### 3.3 线上：崩溃捕获完整链路

```
程序崩溃
   ↓
crash handler 捕获（异常 / 信号 / SEH）
   ↓
生成 minidump（包含寄存器、栈、模块列表）
   ↓
附带环境信息（版本、commit hash、插件列表、OS）
   ↓
上传到符号服务器 / 崩溃收集服务
   ↓
用对应版本的符号文件解析出可读堆栈
   ↓
定位到具体文件/行号，甚至具体插件
```

### 3.4 崩溃处理器的接入位置

**在 main 的 earliest point 初始化，在所有插件之前**：

```cpp
int main(int argc, char** argv) {
  CrashHandler::instance().initialize({
    .dumpDirectory = "crashes",
    .appVersion = APP_VERSION,
    .commitHash = GIT_COMMIT_HASH,
  });

  Application app;
  app.loadPlugins();   // 插件加载过程中的崩溃也能被捕获
  return app.run();
}
```

**为什么必须在最前面**：插件加载、初始化阶段的崩溃同样需要捕获，而且这个阶段最容易出问题。

### 3.5 符号文件管理（最容易被忽略的关键点）

没有符号文件，minidump 就是一堆地址，无法定位。

- 每次 Release 构建**必须归档符号文件**（PDB / `.debug`），与版本号绑定
- 建立符号服务器（SymSrv 兼容格式）或简单的按版本目录存储
- CI 在发布流程里自动上传符号

```cmake
# 生成符号并归档
if(MSVC)
  target_compile_options(core PRIVATE /Zi)
  target_link_options(core PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()
```

### 3.6 插件化项目的崩溃定位特殊点

崩溃转储里要能看出"哪个插件在什么时候崩的"：

- minidump 自带模块列表，能看到加载了哪些插件 DLL
- 在崩溃上下文里附加**当前正在执行的插件名**（通过服务注册表或线程局部变量记录）
- 插件版本信息写进转储的附加数据，便于对应到具体构建

```cpp
// 每个插件 initialize 时记录当前插件
thread_local std::string tls_current_plugin;
void setCurrentPlugin(std::string_view name) { tls_current_plugin = name; }
// crash handler 里读取并写进转储附加数据
```

### 3.7 崩溃处理器的选择

| 方案 | 适用 |
|---|---|
| **Google Crashpad** | 跨平台（Win/Mac/Linux），功能完整，推荐 |
| **Google Breakpad** | 老牌，Crashpad 的前身 |
| **WindowsWER / MiniDumpWriteDump** | 仅 Windows，系统级集成 |
| **Backward-cpp** | 轻量，开发期打印堆栈，不适合线上收集 |

### 3.8 线上崩溃的闭环

崩溃收集不是"存起来就完了"，需要闭环：

1. **聚合**：相同堆栈的崩溃合并，按频率排序
2. **告警**：新崩溃或崩溃率突增时通知
3. **定位**：符号化后的堆栈定位到代码行
4. **修复 → 验证**：修复后观察该崩溃是否消失
5. **回归**：把崩溃场景转成自动化测试用例

---

## 4. 三者的协同关系

```
        构建系统
           │ 产出：二进制 + 符号文件 + 版本号
           ├──────────────┐
           ↓              ↓
        测试体系      崩溃符号库
           │              │
     测试不过不发布    线上崩溃能解析
           │              │
           └──────┬───────┘
                  ↓
            崩溃 → 符号化 → 定位 → 修复 → 补测试 → 重新构建
```

- **构建**为测试提供可重复的产物，为崩溃分析提供符号
- **测试**减少进入线上的 bug，崩溃案例反过来补充测试用例
- **崩溃检查**发现测试没覆盖的问题，反馈给构建和测试

三者必须一起设计——单独的任何一个都不完整。

---

## 5. CI 流水线整合

```yaml
name: build-and-verify
on: [push, pull_request]

jobs:
  build:
    steps:
      - uses: actions/checkout@v4
        with: { fetch-depth: 0 }   # 获取 commit hash
      - run: cmake -B build -DCMAKE_BUILD_TYPE=Release
      - run: cmake --build build --parallel
      - name: Archive symbols
        run: python tools/archive_symbols.py build/bin
      - uses: actions/upload-artifact@v4
        with: { name: binaries, path: build/bin }

  test:
    needs: build
    steps:
      - run: ctest --test-dir build --output-on-failure

  sanitize:
    steps:
      - run: cmake -B build-asan -DENABLE_ASAN=ON -DCMAKE_BUILD_TYPE=Debug
      - run: cmake --build build-asan --parallel
      - run: ctest --test-dir build-asan --output-on-failure
```

---

## 6. 落地优先级

```
第 1 步：构建系统骨架（统一编译选项 + 插件注册函数 + 版本注入）
第 2 步：测试框架接入 + core 层的单元测试
第 3 步：插件生命周期测试 + 集成测试
第 4 步：Sanitizer 构建进 CI
第 5 步：crashpad 接入 + 符号归档流程
第 6 步：崩溃聚合/告警闭环
```

**先做 1~3**，能让你"敢改代码"；**再做 4~5**，能让你"线上可查"；**最后做 6**，是规模上来后的运营能力。

---

*本文与插件架构系列配套：架构解决"怎么组织"，划分解决"边界在哪"，本文解决"怎么稳定交付"。*
