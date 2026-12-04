#pragma once
#include <foundation/foundation_api.h>
#include <foundation/service_registry.h>
#include <foundation/log.h>
#include <foundation/config.h>
#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <utility>

namespace appfw {

// 宿主插件 API 版本。插件清单可声明 api_version；声明且与此不一致则拒绝加载。
// 未声明视为兼容（向后兼容旧插件）。破坏 IPlugin/PluginContext/PluginInfo ABI 时递增。
// V3-5: 给 IPlugin 增加 destroy() 虚函数 → vtable 布局变化 → 1→2。
inline constexpr int kPluginApiVersion = 2;

struct PluginInfo {
  std::string name;
  std::string version;
  std::vector<std::string> dependencies;
};

// 插件上下文：注入的依赖都在这里，显式传递，不查找
struct PluginContext {
  ServiceRegistry& services;
  ILogger& logger;
  IConfig& config;
};

class APPFW_API IPlugin {
public:
  virtual ~IPlugin() = default;
  virtual const PluginInfo& info() const = 0;
  // 生命周期：initialize → (运行) → shutdown → destroy → 析构。
  //   initialize: 注册能力、订阅事件、启动线程、申请资源。
  //   shutdown:   停止线程、退订事件、归还服务；必须幂等（初始化失败回滚也会调用）。
  //   destroy:    shutdown 之后、对象析构之前的最终不可逆清理；释放任何 shutdown
  //               未释放的插件持有资源。默认空实现，宿主保证每个成功 create 的插件
  //               恰好调用一次（含 initialize 失败的回滚路径）。
  virtual bool initialize(const PluginContext& ctx) = 0;
  virtual void shutdown() = 0;
  virtual void destroy() {}
};

using PluginFactory = std::function<std::unique_ptr<IPlugin>()>;

// 拓扑排序结果：order 为可安全初始化的顺序；skipped 为因缺失依赖/成环而跳过的插件。
struct TopologyOrder {
  std::vector<std::string> order;
  std::vector<std::pair<std::string, std::string>> skipped;  // {name, 原因}
};

// 全局插件注册表（单例）
class APPFW_API PluginRegistry {
public:
  static PluginRegistry& instance();
  ~PluginRegistry();   // 显式声明，.cpp 里定义（Impl 是不完整类型，必须在 .cpp 里析构）
  void registerFactory(const std::string& name, const std::string& version,
                       std::vector<std::string> dependencies, PluginFactory factory);
  std::unique_ptr<IPlugin> create(const std::string& name) const;
  std::vector<std::string> names() const;

  // 按 dependencies 拓扑排序的初始化顺序（Kahn 算法，同层字母序平局 → 确定性）。
  // 缺失依赖或成环的插件进入 skipped（附原因），不进入 order，不会被初始化。
  TopologyOrder topologicalOrder() const;
  void setCurrentPlugin(const std::string& name);
  std::string currentPlugin() const;

  // 从注册表中删除指定插件名（卸载 DLL 前必须先调，析构 std::function
  // 须在 DLL 还在内存时完成——否则 SIGSEGV，已验证的根因）。
  void removeFactories(const std::vector<std::string>& names);

  // 清空全部（不推荐，仅用于进程退出阶段或测试）
  void clearAllFactories();

  // ===== 给 PluginLoader 用的 modify-tracking =====
  //
  // 问题背景：之前用 std::set_difference(before, after) 找 entry 期间
  // 新注册的 key。但如果 entry 覆盖了已有的同名插件（另一个 DLL 注册的），
  // set_difference 不会把这个 key 算进去（before 和 after 里都有）→
  // PluginLoader 的 my_plugins_ 漏记 → 析构时不 removeFactories →
  // FreeLibrary 后 Registry 里留下悬空 factory → SIGSEGV。
  //
  // 修法：registerFactory 每次都记录被修改（新增或覆盖）的 key，
  // loadOne 在 entry 调用前 clearModified()，调用后 consumeModified()
  // → 拿到完整 key 列表，包括被覆盖的。
  void clearModified();
  std::vector<std::string> consumeModified();

private:
  PluginRegistry();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace appfw
