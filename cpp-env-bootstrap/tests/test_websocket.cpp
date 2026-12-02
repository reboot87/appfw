#include <foundation/websocket.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>

TEST(WebSocket, FactoryNonNullInitiallyStoppedCloseSafe) {
  auto s = appfw::createWebSocketServer();
  ASSERT_NE(s, nullptr);
  EXPECT_FALSE(s->running());
  EXPECT_NO_THROW(s->close()); // 未 listen 时 close 也安全（幂等）
}

#ifndef APPFW_HAS_IXWEBSOCKET
TEST(WebSocket, StubListenReturnsFalse) {
  auto s = appfw::createWebSocketServer();
  EXPECT_FALSE(s->listen(18924, [](std::uint64_t, const std::string&) {}));
  EXPECT_FALSE(s->running());
}
#endif
