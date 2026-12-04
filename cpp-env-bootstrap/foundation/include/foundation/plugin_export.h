#pragma once
#include <foundation/foundation_api.h>
#include <memory>
#include <vector>

// ========== 插件统一注册入口 ==========
//
// 架构：
//   插件 DLL 被 PluginLoader 加载后，Loader 显式调用 DLL 导出的
//   appfw_plugin_entry 函数。插件在这个函数体里调
//   PluginRegistry::instance().registerFactory() 完成自注册。
//
//   为什么不用 .init section 自动触发：
//     C++ DLL 的静态变量初始化（__do_global_ctors）发生在 DllMain
//     DLL_PROCESS_ATTACH 时。MinGW 下 SHARED DLL 的 .init 执行顺序
//     可能依赖 Windows Loader 的依赖拓扑排序——但如果 entry 函数
//     里调了其他 DLL 的 API（PluginRegistry 在 foundation.dll），就会有
//     初始化顺序依赖问题。把注册移到 Loader 显式调用时做，
//     Loader 可以先确保所有依赖 DLL （foundation.dll）已经加载并初始化完毕，
//     再调 entry → 零风险。
//
//   跨 DLL 边界必须 extern "C"，禁止 name mangling。
//   所有插件导出同名函数，与插件无关——PluginLoader 统一 dlsym。
//
// 用法（插件 .cpp 里）：
//   #include <foundation/plugin_export.h>
//   PLUGIN_REGISTER(NetworkPlugin, "network", "1.0.0")              // 无依赖
//   PLUGIN_REGISTER(Foo, "foo", "1.0.0", "bar", "baz")             // 依赖 bar、baz
//
// 依赖在注册时携带（早于 create/initialize），宿主据此拓扑排序初始化顺序。
// 支持 0~8 个依赖；无依赖时省略后续参数。内部用计数分发（GET_MACRO + 哨兵 ~）
// 规避 -Wpedantic 对变参宏零实参的告警，保证 -Werror 下编译通过。

#if defined(_WIN32) || defined(__CYGWIN__)
  #define PLUGIN_ENTRY_API __declspec(dllexport)
#else
  #define PLUGIN_ENTRY_API __attribute__((visibility("default")))
#endif

// ---- 实现细节：按实参个数分发到 APPFW_PLUGIN_REG_N（N = 实参总数 = 3 + 依赖数）----
// APPFW_PLUGIN_REG_IMPL 是非变参宏（4 固定参数）；VecInit 带外层括号以容纳其中的逗号。
#define APPFW_PLUGIN_REG_IMPL(Class, Name, Ver, VecInit) \
  extern "C" PLUGIN_ENTRY_API void appfw_plugin_entry() { \
    appfw::PluginRegistry::instance().registerFactory( \
      Name, Ver, VecInit, \
      []() -> std::unique_ptr<appfw::IPlugin> { return std::make_unique<Class>(); }); \
  }

#define APPFW_GET_MACRO(_1,_2,_3,_4,_5,_6,_7,_8,_9,_10,_11,_12,NAME,...) NAME
#define APPFW_PLUGIN_REG_DISPATCH(...) APPFW_GET_MACRO(__VA_ARGS__, \
  APPFW_PLUGIN_REG_12, APPFW_PLUGIN_REG_11, APPFW_PLUGIN_REG_10, APPFW_PLUGIN_REG_9, \
  APPFW_PLUGIN_REG_8,  APPFW_PLUGIN_REG_7,  APPFW_PLUGIN_REG_6,  APPFW_PLUGIN_REG_5, \
  APPFW_PLUGIN_REG_4,  APPFW_PLUGIN_REG_3,  APPFW_PLUGIN_REG_2,  APPFW_PLUGIN_REG_1, \
  ~)(__VA_ARGS__)

#define APPFW_PLUGIN_REG_1(...)  static_assert(false, "PLUGIN_REGISTER: missing Name and Version arguments")
#define APPFW_PLUGIN_REG_2(...)  static_assert(false, "PLUGIN_REGISTER: missing Version argument")
#define APPFW_PLUGIN_REG_12(...) static_assert(false, "PLUGIN_REGISTER: at most 8 dependencies are supported")

#define APPFW_PLUGIN_REG_3(C,N,V)                         APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{}))
#define APPFW_PLUGIN_REG_4(C,N,V,d1)                      APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1}))
#define APPFW_PLUGIN_REG_5(C,N,V,d1,d2)                   APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1,d2}))
#define APPFW_PLUGIN_REG_6(C,N,V,d1,d2,d3)                APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3}))
#define APPFW_PLUGIN_REG_7(C,N,V,d1,d2,d3,d4)             APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4}))
#define APPFW_PLUGIN_REG_8(C,N,V,d1,d2,d3,d4,d5)          APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5}))
#define APPFW_PLUGIN_REG_9(C,N,V,d1,d2,d3,d4,d5,d6)       APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5,d6}))
#define APPFW_PLUGIN_REG_10(C,N,V,d1,d2,d3,d4,d5,d6,d7)   APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5,d6,d7}))
#define APPFW_PLUGIN_REG_11(C,N,V,d1,d2,d3,d4,d5,d6,d7,d8) APPFW_PLUGIN_REG_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5,d6,d7,d8}))

#define PLUGIN_REGISTER(...) APPFW_PLUGIN_REG_DISPATCH(__VA_ARGS__)

// ========== 多插件 DLL 注册（一个 DLL 注册多个插件） ==========
//
// PLUGIN_REGISTER 每个 DLL 只能用一次（它定义 appfw_plugin_entry）。
// 若一个 DLL 要注册多个插件，用下面三个宏包出一个 entry 函数：
//
//   PLUGIN_ENTRY_BEGIN()
//     PLUGIN_ENTRY_ADD(AlphaPlugin, "alpha", "1.0.0")
//     PLUGIN_ENTRY_ADD(BetaPlugin,  "beta",  "1.0.0", "alpha")
//   PLUGIN_ENTRY_END()
//
// 依赖写法与 PLUGIN_REGISTER 完全一致（0~8 个）。内部同样用计数分发，
// 规避 -Wpedantic 对变参宏零实参的告警，保证 -Werror 编译通过。
// 与 PLUGIN_REGISTER 互斥：同一个 DLL 只能选其一（都展开为 appfw_plugin_entry 会重复定义）。

#define PLUGIN_ENTRY_BEGIN() \
  extern "C" PLUGIN_ENTRY_API void appfw_plugin_entry() {

#define APPFW_ENTRY_ADD_IMPL(Class, Name, Ver, VecInit) \
  appfw::PluginRegistry::instance().registerFactory( \
    Name, Ver, VecInit, \
    []() -> std::unique_ptr<appfw::IPlugin> { return std::make_unique<Class>(); });

#define APPFW_ENTRY_ADD_DISPATCH(...) APPFW_GET_MACRO(__VA_ARGS__, \
  APPFW_ENTRY_ADD_12, APPFW_ENTRY_ADD_11, APPFW_ENTRY_ADD_10, APPFW_ENTRY_ADD_9, \
  APPFW_ENTRY_ADD_8,  APPFW_ENTRY_ADD_7,  APPFW_ENTRY_ADD_6,  APPFW_ENTRY_ADD_5, \
  APPFW_ENTRY_ADD_4,  APPFW_ENTRY_ADD_3,  APPFW_ENTRY_ADD_2,  APPFW_ENTRY_ADD_1, \
  ~)(__VA_ARGS__)

#define APPFW_ENTRY_ADD_1(...)  static_assert(false, "PLUGIN_ENTRY_ADD: missing Name and Version arguments")
#define APPFW_ENTRY_ADD_2(...)  static_assert(false, "PLUGIN_ENTRY_ADD: missing Version argument")
#define APPFW_ENTRY_ADD_12(...) static_assert(false, "PLUGIN_ENTRY_ADD: at most 8 dependencies are supported")

#define APPFW_ENTRY_ADD_3(C,N,V)                          APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{}))
#define APPFW_ENTRY_ADD_4(C,N,V,d1)                       APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1}))
#define APPFW_ENTRY_ADD_5(C,N,V,d1,d2)                    APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1,d2}))
#define APPFW_ENTRY_ADD_6(C,N,V,d1,d2,d3)                 APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3}))
#define APPFW_ENTRY_ADD_7(C,N,V,d1,d2,d3,d4)              APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4}))
#define APPFW_ENTRY_ADD_8(C,N,V,d1,d2,d3,d4,d5)           APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5}))
#define APPFW_ENTRY_ADD_9(C,N,V,d1,d2,d3,d4,d5,d6)        APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5,d6}))
#define APPFW_ENTRY_ADD_10(C,N,V,d1,d2,d3,d4,d5,d6,d7)    APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5,d6,d7}))
#define APPFW_ENTRY_ADD_11(C,N,V,d1,d2,d3,d4,d5,d6,d7,d8) APPFW_ENTRY_ADD_IMPL(C,N,V,(std::vector<std::string>{d1,d2,d3,d4,d5,d6,d7,d8}))

#define PLUGIN_ENTRY_ADD(...) APPFW_ENTRY_ADD_DISPATCH(__VA_ARGS__)

#define PLUGIN_ENTRY_END() }
