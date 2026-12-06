#pragma once

// V3-9: 应用控制通道（core 内部组件，不在 include/core 导出）。
//
// 组成：
//   1. pidfile 独占锁（Windows 禁止共享句柄 / POSIX flock LOCK_EX|LOCK_NB）
//      —— 单实例守卫 + stale 清理（上次崩溃残留时锁可获取则覆盖）。
//      注意：Windows 命名管道允许同名多实例（PIPE_UNLIMITED_INSTANCES），
//      端点绑定无法充当单实例守卫，故必须靠 pidfile 文件锁。
//   2. RPC server（复用 foundation rpc_transport + JsonRpcDispatcher）：
//        app.stop   → requestStop()，返回 {"stopped": true, "pid": N}
//        app.status → {pid, version, commit, started_at, plugins}
//   3. 析构统一清理：停 server → 释放锁 → 删 pidfile。
//
// 桩构建（APPFW_USE_NLOHMANN=OFF）：available() 为 false，start() 返回
// false + error；调用方（run --foreground）据此降级为仅 Ctrl-C/SIGTERM 停止。

#include <foundation/result.h>

#include <memory>
#include <string>
#include <vector>

namespace appfw {

class ControlServer {
public:
  // endpoint_name：逻辑端点名（rpcEndpoint 解析为平台地址）。
  // pidfile_path：pidfile 全路径。version/commit 来自 appVersion()/gitCommitHash()。
  ControlServer(std::string endpoint_name, std::string pidfile_path,
                std::string version, std::string commit);
  ~ControlServer();
  ControlServer(const ControlServer&) = delete;
  ControlServer& operator=(const ControlServer&) = delete;

  // 编译期能力：是否具备 JSON/RPC（桩构建为 false）。
  static bool available();

  // 抢 pidfile 锁 + 写 pidfile + 起 RPC server。
  // 失败返回 false 并填 error（已有实例 / pidfile 不可写 / 端点启动失败 / 桩构建）。
  bool start(Error& error);

  // 更新已加载插件快照（插件初始化完成后调用）。线程安全。
  void setPlugins(std::vector<std::string> plugins);

  // 停 server + 释放锁 + 删 pidfile。幂等；析构自动调用。
  void stop();

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace appfw
