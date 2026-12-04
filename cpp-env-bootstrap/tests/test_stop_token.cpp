// V3-5: 进程级优雅停止令牌的语义与幂等性。
#include <core/stop_token.h>
#include <gtest/gtest.h>

TEST(StopToken, InitiallyNotRequested) {
  appfw::resetStopForTesting();
  EXPECT_FALSE(appfw::isStopRequested());
}

TEST(StopToken, RequestAndReset) {
  appfw::resetStopForTesting();
  appfw::requestStop();
  EXPECT_TRUE(appfw::isStopRequested());
  appfw::resetStopForTesting();
  EXPECT_FALSE(appfw::isStopRequested());
}

TEST(StopToken, InstallHandlerIdempotent) {
  // 多次安装不应崩溃；call_once 保证只装一次，返回值一致。
  const bool r1 = appfw::installStopSignalHandler();
  const bool r2 = appfw::installStopSignalHandler();
  EXPECT_EQ(r1, r2);
  appfw::resetStopForTesting();
}
