// V3-9: 控制通道集成测试。
// 同进程内 ControlServer（真实 pidfile 锁 + 真实平台 RPC 传输）+ RPC client，
// 验证 app.status 快照字段、app.stop 触发 requestStop、单实例拒绝、
// stale pidfile 回收与析构清理。
//
// 仅在 APPFW_HAS_NLOHMANN 下编译（与 test_rpc_e2e 同一门控）。
#include <core/stop_token.h>
#include <foundation/id.h>
#include <foundation/rpc_transport.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "control_server.h"  // core/src 内部头（tests 通过 include dir 引入）

#ifdef APPFW_HAS_NLOHMANN

namespace fs = std::filesystem;

namespace {

struct ControlFixture {
  const std::string endpoint = "test-control-" + appfw::newUuid();
  const fs::path pidfile =
      fs::temp_directory_path() / ("appfw-test-" + appfw::newUuid() + ".pid");
};

}  // namespace

TEST(Control, StatusSnapshotAndStopRoundTrip) {
  appfw::resetStopForTesting();
  ControlFixture f;
  {
    appfw::ControlServer server(f.endpoint, f.pidfile.string(), "9.9.9", "deadbeef");
    appfw::Error err;
    ASSERT_TRUE(server.start(err)) << err.message;
    std::error_code ec;
    ASSERT_TRUE(fs::exists(f.pidfile, ec));

    auto client = appfw::createRpcClient(appfw::rpcEndpoint(f.endpoint), err);
    ASSERT_TRUE(client) << err.message;

    auto st = client->call("app.status", nullptr);
    ASSERT_TRUE(st.ok()) << st.error().message;
    EXPECT_EQ(st.value()["version"].get<std::string>(), "9.9.9");
    EXPECT_EQ(st.value()["commit"].get<std::string>(), "deadbeef");
    EXPECT_GT(st.value()["pid"].get<long long>(), 0);
    EXPECT_FALSE(st.value()["started_at"].get<std::string>().empty());
    EXPECT_TRUE(st.value()["plugins"].empty());

    // setPlugins 后快照更新
    server.setPlugins({"alpha", "beta"});
    auto st2 = client->call("app.status", nullptr);
    ASSERT_TRUE(st2.ok()) << st2.error().message;
    ASSERT_EQ(st2.value()["plugins"].size(), 2u);
    EXPECT_EQ(st2.value()["plugins"][0].get<std::string>(), "alpha");
    EXPECT_EQ(st2.value()["plugins"][1].get<std::string>(), "beta");

    // app.stop → requestStop + 返回 stopped/pid
    EXPECT_FALSE(appfw::isStopRequested());
    auto sp = client->call("app.stop", nullptr);
    ASSERT_TRUE(sp.ok()) << sp.error().message;
    EXPECT_TRUE(sp.value()["stopped"].get<bool>());
    EXPECT_EQ(sp.value()["pid"].get<long long>(),
              st.value()["pid"].get<long long>());
    EXPECT_TRUE(appfw::isStopRequested());
    client->close();

    server.stop();
    EXPECT_FALSE(fs::exists(f.pidfile, ec)) << "pidfile should be removed on stop";
  }
  appfw::resetStopForTesting();
}

TEST(Control, SecondInstanceRejectedBeforeDoingWork) {
  appfw::resetStopForTesting();
  ControlFixture f;
  appfw::ControlServer first(f.endpoint, f.pidfile.string(), "1.0.0", "aaa");
  appfw::Error err;
  ASSERT_TRUE(first.start(err)) << err.message;

  // 同 pidfile 的第二个实例必须被拒绝（Windows 命名管道同名不互斥，靠 pidfile）。
  appfw::ControlServer second(f.endpoint, f.pidfile.string(), "1.0.0", "aaa");
  appfw::Error err2;
  EXPECT_FALSE(second.start(err2));
  EXPECT_NE(err2.message.find("already running"), std::string::npos) << err2.message;

  first.stop();
  appfw::resetStopForTesting();
}

TEST(Control, StalePidfileReclaimed) {
  appfw::resetStopForTesting();
  ControlFixture f;
  // 上次崩溃残留的 pidfile：文件存在但没有任何进程持有锁。
  std::ofstream(f.pidfile) << "pid=999999\nendpoint=stale\n";
  ASSERT_TRUE(fs::exists(f.pidfile));

  appfw::ControlServer server(f.endpoint, f.pidfile.string(), "1.0.0", "bbb");
  appfw::Error err;
  ASSERT_TRUE(server.start(err)) << "stale pidfile should be reclaimed: " << err.message;
  server.stop();
  EXPECT_FALSE(fs::exists(f.pidfile));
  appfw::resetStopForTesting();
}

#endif  // APPFW_HAS_NLOHMANN
