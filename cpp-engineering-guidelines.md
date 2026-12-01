# 从顶级 C++ 开源项目提炼的工程规范

> 以 GitHub 上一流的 C++ 应用为「活体教材」，总结**应当遵守的准则（DO）**与**禁止的操作（DON'T）**。
> 主干规范参考 C++ Core Guidelines，并融合 LLVM、Qt/KDE、Chromium、Google 等项目的工程实践。

---

## 0. 使用方法：如何把这些项目当教材读

### 0.1 教材分工（按你想学的规范类型选项目）

| 想学的规范类型 | 首选教材 | 次选教材 |
|---|---|---|
| RAII、所有权、类型安全 | `llvm/llvm-project`、`qt/qtbase` | `ClickHouse/ClickHouse` |
| 接口设计、ABI 稳定 | `qt/qtbase`（Pimpl 典范）、`googleapis` 风格 | `KDE/plasma-desktop` |
| 并发与线程模型 | `ClickHouse/ClickHouse`、`facebook/rocksdb` | `envoyproxy/envoy` |
| 错误处理与异常安全 | `llvm/llvm-project`、`Qt` | `ONLYOFFICE/DocumentServer` |
| 性能优化与零开销 | `ClickHouse/ClickHouse`、`duckdb/duckdb` | `ggml-org/llama.cpp` |
| 构建系统与工程化 | `Kitware/CMake`、`ninja-build/ninja` | `llvm/llvm-project` |
| 代码风格与格式化 | `llvm/llvm-project`、`KDE`、`Godot` | `chromium/chromium` |
| 测试与可诊断性 | `godotengine/godot`、`Kitware/VTK` | `opencv/opencv` |

### 0.2 阅读顺序（五步法）

1. **先读规约**：仓库根目录的 `CONTRIBUTING.md`、`docs/`、`CODE_OF_CONDUCT.md`，以及 `.clang-format`、`.clang-tidy`、`compile_commands.json`。
2. **再看构建**：`CMakeLists.txt` / `BUILD.gn` / `meson.build`，看它如何划分目标、暴露头文件、控制编译选项。
3. **进核心模块**：只读一个子系统（如 LLVM 的 `llvm/lib/Support`、ClickHouse 的 `src/Common`），看它如何封装资源、表达所有权。
4. **对照测试**：同一个模块的 `unittest` / `tests`，看它如何构造边界条件与错误路径。
5. **查 CI 配置**：`.github/workflows/` 里的 lint、sanitizer、静态分析步骤——**规范真正的落地形态在这里**。

### 0.3 权威规范原文（建议收藏）

- C++ Core Guidelines：<https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines>
- LLVM Coding Standards：<https://llvm.org/docs/CodingStandards.html>
- Google C++ Style Guide：<https://google.github.io/styleguide/cppguide.html>
- Qt Coding Style：<https://wiki.qt.io/Qt_Coding_Style>
- KDE Coding Style：<https://community.kde.org/Policies/CodingStyle>
- Chromium C++ Style：仓库内 `styleguide/c++/c++.md`

---

## 1. 应当遵守的规范（DO）

### 1.1 资源与所有权

**DO-01｜所有动态资源在构造时获取、在析构时释放（RAII）。**
- 原理：把资源生命周期绑定到对象生命周期，提前 return、抛异常时仍能自动释放。
- 反面对比：`FILE* f = fopen(...); /* ... */ fclose(f);` 中间任何 return 都会泄漏。
- 正面：`std::ifstream f{name};` 或 `std::lock_guard<std::mutex> lock{m};`
- 出处：LLVM `llvm::raw_fd_ostream`、Qt `QFile`、ClickHouse `ScopeGuard`。
- 对应规则：P.8、I.8、R 系列。

**DO-02｜所有权必须在接口中显式表达。**
- 独占转移用 `std::unique_ptr<T>` 按值传参或返回；共享用 `std::shared_ptr<T>`；借用用 `T*` 或 `T&` 并注明不拥有。
- 出处：`llvm::Expected`、`ClickHouse` 大量 `std::unique_ptr` 返回的工厂函数。
- 对应规则：I.11、F.26、F.27、R.20。

**DO-03｜用标准库容器代替手写动态数组。**
- `std::vector` / `std::string` / `std::array` 自带正确的拷贝、移动、析构语义。
- 出处：LLVM 的 `SmallVector`（在小对象场景下避免堆分配，但仍保持 RAII）。
- 对应规则：P.11、SL.con。

**DO-04｜资源管理类遵守 Rule of Five（或显式删除拷贝）。**
- 定义了析构、拷贝构造、拷贝赋值、移动构造、移动赋值中的任意一个，就要把五个都想清楚。
- 出处：`llvm/llvm-project` 中大量 `= delete` 的不可拷贝类型。
- 对应规则：C.20、R.11。

### 1.2 接口与类型安全

**DO-05｜接口显式、强类型，避免 `void*` 和裸 `int` 表达语义。**
- 用 `Point`、`Size`、`std::chrono::milliseconds` 等带语义的类型，而不是 `int,int` / `long long`。
- 出处：Qt 的 `QPoint`、`QSize`、`QElapsedTimer`；`std::chrono` 在 Chromium/LLVM 中的普遍使用。
- 对应规则：I.1、I.4。

**DO-06｜用 `not_null` / `span` / `gsl::owner` 表达指针契约。**
- 不可为空的指针用 `not_null<T>`；数组范围用 `span<const T>` 传递，保留长度信息。
- 对应规则：I.12、I.13、P.6。

**DO-07｜前置/后置条件用 `Expects()` / `Ensures()` 显式声明。**
- 出处：GSL 与采用 Contract 的模块；LLVM 的断言体系（`assert` + `LLVM_ATTRIBUTE`）。
- 对应规则：I.5、I.6、I.7、I.8。

**DO-08｜模板接口用 C++20 concepts 约束参数。**
- 让错误发生在实例化点且信息可读，而不是深埋在模板展开里。
- 出处：现代 `llvm-project`、`range-v3`、`DuckDB` 的新代码。
- 对应规则：I.9、T 系列。

**DO-09｜参数数量控制在 4 个以内；相邻同类型参数要有区分。**
- 出处：Qt API 广泛用参数对象（如 `QPainter` 状态、`QStyleOption`）替代长参数列表。
- 对应规则：I.23、I.24。

**DO-10｜库的稳定 ABI 用 Pimpl 隔离实现。**
- 出处：Qt 的 `Q_D` / `Q_Q` 私有实现指针是工业级范例。
- 对应规则：I.27。

### 1.3 生命周期与指针

**DO-11｜绝不返回局部对象的指针或引用。**
- 对应规则：F.43。

**DO-12｜区分「拥有者指针」和「观察者指针」，默认裸指针不拥有。**
- 出处：Chromium 的 `raw_ptr<T>` / `scoped_refptr<T>` 分类体系。

**DO-13｜非空假设要由类型或断言保证，不要靠注释。**

### 1.4 并发

**DO-14｜优先不可变数据；共享可变状态必须有明确同步。**
- 原理：常量不会数据竞争（P.10）。
- 出处：ClickHouse 的 `PODArray` 与线程本地缓存设计、RocksDB 的并发控制。

**DO-15｜用 RAII 锁（`lock_guard` / `unique_lock` / `std::scoped_lock`），禁止裸 `lock()`/`unlock()`。**
- 对应规则：I.7、CP.20。

**DO-16｜跨线程或异步使用的 lambda 禁止按引用捕获局部变量。**
- 出处：LLVM/Chromium 中对异步任务捕获的严格审查。
- 对应规则：F.53、CP.9。

**DO-17｜避免非 `const` 全局变量与复杂单例。**
- 对应规则：I.2、I.3。

### 1.5 错误处理

**DO-18｜用异常或 `Expected<T, E>` 表达「函数无法完成承诺的任务」。**
- 出处：LLVM 明确弃用异常，改用 `llvm::Expected<T>` 和 `llvm::Error`；现代项目大量采用 `std::expected`（C++23）。
- 对应规则：I.10、E 系列。

**DO-19｜资源清理走 RAII，错误路径不放过任何已获取资源。**

**DO-20｜不忽略重要错误返回值；`[[nodiscard]]` 标记关键返回。**

### 1.6 性能

**DO-21｜遵循零开销抽象：不为不用的特性付费。**
- 出处：ClickHouse/DuckDB 用模板与 SIMD  intrinsics 在保持高级接口的同时榨干硬件。
- 对应规则：P.9、P.10、Per 系列。

**DO-22｜小函数且时间敏感才用 `inline`；优先让编译器内联。**
- 对应规则：F.5。

**DO-23｜参数传递：廉价拷贝类型按值传，其余按 `const&` 传；需要移动时按 `T&&` 传。**
- 对应规则：F.16、F.18。

**DO-24｜优先标准库与成熟基础库，不重复造轮子。**
- 出处：LLVM 的 `StringRef`、`ArrayRef` 已封装好边界检查与视图语义。
- 对应规则：P.13。

### 1.7 工程化与可维护性

**DO-25｜用构建系统声明依赖关系，不靠手动拷贝头文件或全局变量。**
- 出处：CMake 的 target-based 设计、`ninja` 的显式依赖图。

**DO-26｜开箱即用地接入 clang-format + clang-tidy，把风格固化为配置。**
- 出处：几乎所有推荐项目根目录都有 `.clang-format`；LLVM 提供 `clang-format-diff.py`。

**DO-27｜CI 中跑 Sanitizer（ASan/UBSan/TSan）与静态分析。**
- 出处：Chromium、LLVM、ClickHouse 的 CI 都有 ASan/TSan 构建。

**DO-28｜头文件自包含：每个 `.h` 单独编译能通过。**

---

## 2. 禁止的操作（DON'T）

| 编号 | 禁止的操作 | 危害 | 正确做法 |
|---|---|---|---|
| DON'T-01 | 用裸 `new` / `delete` 管理资源 | 泄漏、重复释放、异常路径失效 | `make_unique` / `make_shared` / 容器 |
| DON'T-02 | 用 `malloc/free` 搭配 C++ 对象 | 构造/析构不执行，UB | `new` 或标准容器 |
| DON'T-03 | 用裸指针转移所有权 | 所有权不明，双重释放 | `unique_ptr` 按值传递 |
| DON'T-04 | 返回局部对象的地址或引用 | 悬垂指针/引用，UB | 按值返回或 `unique_ptr` |
| DON'T-05 | `delete` 后继续访问指针 | 悬垂访问，UB | 置 `nullptr` 或改用智能指针 |
| DON'T-06 | 数组退化为 `T*` 后丢失长度 | 越界、缓冲区溢出 | `span` / `vector` / `array` |
| DON'T-07 | 用 `void*` 做通用接口 | 丢失类型安全，易误用 | 模板、concepts、强类型 |
| DON'T-08 | 手写 `lock()`/`unlock()` 配对 | 异常/return 导致死锁 | `lock_guard` / `scoped_lock` |
| DON'T-09 | 异步 lambda 按引用捕获局部变量 | 悬垂引用，数据竞争 | 按值捕获或 `shared_ptr` |
| DON'T-10 | 用可变全局变量传递状态 | 隐藏依赖、数据竞争 | 显式参数或受控单例 |
| DON'T-11 | 忽略错误码 / 异常 | 静默失败、错误结果 | `Expected` / 异常 / `nodiscard` |
| DON'T-12 | 用异常做正常控制流 | 性能差、逻辑混乱 | 用返回值表达预期分支 |
| DON'T-13 | 在析构函数中抛异常 | 栈展开时 terminate | 析构中捕获并处理 |
| DON'T-14 | 未定义拷贝/移动语义就把资源类放进容器 | 浅拷贝、双重释放 | Rule of Five 或 `= delete` |
| DON'T-15 | 用 `const_cast` 去除 `const` 修改对象 | 修改真正 const 对象是 UB | 从源头设计正确的 const |
| DON'T-16 | 用 C 风格强制转换 `(T)x` | 混淆 const/reinterpret 语义 | `static_cast` / `dynamic_cast` 等 |
| DON'T-17 | 依赖未初始化变量或求值顺序 | UB，结果不可预测 | 初始化所有变量，避免表达式副作用 |
| DON'T-18 | 用魔数表达长度/单位/状态 | 可读性差、易错 | 常量、枚举、`std::chrono` |
| DON'T-19 | 过早优化并牺牲接口清晰度 | 难维护、易出错 | 先度量，再优化热点 |
| DON'T-20 | 在头文件中定义非 `inline` 的全局变量/函数 | ODR 违反、链接冲突 | `inline` 变量或在 `.cpp` 定义 |
| DON'T-21 | 跨 ABI 边界暴露 STL 容器 | 不同编译器/版本 ABI 不兼容 | Pimpl + 稳定 C 接口 |
| DON'T-22 | 忽略编译警告 | 警告常是潜在 bug | `-Wall -Wextra -Werror` |
| DON'T-23 | 用 `using namespace std;` 污染头文件 | 名字冲突 | 在 `.cpp` 内或用限定名 |
| DON'T-24 | 把 assert 当作运行时错误检查 | Release 下被移除 | 运行时用 `Expects` / 异常 |

---

## 3. 项目 → 规范映射速查表

| 项目 | 最能学到什么 |
|---|---|
| `llvm/llvm-project` | RAII、`StringRef`/`ArrayRef`、`Expected/Error`、断言体系、构建与 CI |
| `qt/qtbase` | Pimpl、信号槽、对象所有权、API 设计、 moc 元对象体系 |
| `KDE/plasma-desktop` | 插件架构、KDE 编码风格、QML/C++ 边界 |
| `ClickHouse/ClickHouse` | 高性能模板、SIMD、线程池、零拷贝、内存管理 |
| `duckdb/duckdb` | 向量化执行、现代 C++ 接口、异常安全 |
| `facebook/rocksdb` | 并发控制、RAII 封装、性能敏感代码 |
| `envoyproxy/envoy` | 异步网络、线程模型、可观测性 |
| `ggml-org/llama.cpp` | 极简依赖、跨平台编译、C/C++ 混合、手动内存优化 |
| `godotengine/godot` | 引擎架构、C++ 风格指南、测试体系 |
| `blender/blender` | C/C++ 混合、大规模代码库组织、插件系统 |
| `Krita` / `Aseprite` | Qt/C++ GUI 应用结构、图像管线 |
| `Kitware/CMake` / `ninja-build/ninja` | 构建系统本身的设计、依赖管理 |

---

## 4. 工具链落地：把规范固化成配置

### 4.1 `.clang-format`（风格统一）

以 LLVM 风格为基础，可按团队微调：

```yaml
BasedOnStyle: LLVM
IndentWidth: 4
ColumnLimit: 100
BreakBeforeBraces: Allman
AllowShortFunctionsOnASingleLine: None
SortIncludes: true
```

### 4.2 `.clang-tidy`（静态检查，对应上面多数规则）

```yaml
Checks: >
  bugprone-*,
  cppcoreguidelines-*,
  modernize-*,
  performance-*,
  readability-*,
  -cppcoreguidelines-avoid-magic-numbers,
  -readability-magic-numbers
WarningsAsErrors: ''
HeaderFilterRegex: '.*'
CheckOptions:
  - key: cppcoreguidelines-pro-type-member-init.IgnoreArrays
    value: 'true'
```

重点启用项与对应规范：
- `cppcoreguidelines-owning-memory` → DON'T-01/03
- `cppcoreguidelines-pro-bounds-array-to-pointer-decay` → DON'T-06
- `cppcoreguidelines-pro-type-const-cast` → DON'T-15
- `cppcoreguidelines-pro-type-cstyle-cast` → DON'T-16
- `bugprone-use-after-move` → DON'T-05
- `bugprone-lambda-function-name` / `bugprone-exception-escape` → DON'T-13
- `modernize-use-nodiscard` → DO-20
- `performance-unnecessary-value-param` → DO-23

### 4.3 Sanitizer（运行时检查）

```bash
cmake -S . -B build-asan \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-asan -j
ctest --test-dir build-asan --output-on-failure
```

- **ASan**：捕获 use-after-free、越界、泄漏（DON'T-04/05/06）
- **UBSan**：捕获未定义行为（DON'T-15/17）
- **TSan**：捕获数据竞争（DON'T-08/09/10）

### 4.4 CI 门禁（示例）

```yaml
name: cpp-quality
on: [push, pull_request]
jobs:
  format:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - run: clang-format --dry-run --Werror $(git ls-files '*.cpp' '*.h')
  tidy:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - run: cmake -S . -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
      - run: run-clang-tidy -p build -quiet
  sanitize:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - run: cmake -S . -B build -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -g"
      - run: cmake --build build -j
      - run: ctest --test-dir build --output-on-failure
```

---

## 5. Code Review 检查清单

每次 Review 对照问一遍：

- [ ] 资源是否全部由 RAII 管理？有没有裸 `new/delete`？
- [ ] 所有权的转移/借用是否在接口上表达清楚？
- [ ] 指针/引用是否可能为空或悬垂？有没有 `not_null` / `span` 保护？
- [ ] 锁是否用 RAII 包装？异步 lambda 是否按值捕获？
- [ ] 错误路径是否都处理了？有没有被忽略的返回值？
- [ ] 参数传递方式是否符合值/const&/&& 的规则？
- [ ] 是否存在 C 风格转换、`const_cast`、魔数？
- [ ] 头文件是否自包含？是否污染了命名空间？
- [ ] 析构函数是否 noexcept？资源类是否遵守 Rule of Five？
- [ ] 编译是否 `-Wall -Wextra -Werror` 通过？CI 是否跑 sanitizer？

---

## 6. 速记口诀

> **资源 RAII，所有权显式；类型要强，接口要窄。
> 不返回局部址，不裸锁不裸 new；不吞错误不迷信 assert。
> 常量优先，零开销为先；警告即错误，CI 守门。**

---

*文档基于 C++ Core Guidelines、LLVM Coding Standards、Qt/KDE/Google/Chromium 风格指南，以及上述 GitHub 项目的工程实践整理。*
