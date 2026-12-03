#include <core/cli.h>
#include <foundation/log.h>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
// 构造可写、以 null 结尾的 argv，避免 string literal 转 char* 的弃用告警。
int run(appfw::CliApp& cli, appfw::ILogger& log, std::vector<std::string> args) {
  std::vector<std::vector<char>> bufs;
  std::vector<char*> argv;
  bufs.reserve(args.size());
  for (auto& a : args) {
    bufs.emplace_back(a.begin(), a.end());
    bufs.back().push_back('\0');
    argv.push_back(bufs.back().data());
  }
  argv.push_back(nullptr);
  return cli.run(static_cast<int>(args.size()), argv.data(), log);
}
} // namespace

TEST(Cli, DispatchesRegisteredCommandByFirstArg) {
  appfw::CliApp cli;
  appfw::NullLogger log;
  cli.registerCommand("ping", "pings", [](const std::vector<std::string>&, appfw::ILogger&) {
    return 42;
  });
  EXPECT_EQ(run(cli, log, {"app", "ping"}), 42);
}

TEST(Cli, PassesRemainingArgsToCommand) {
  appfw::CliApp cli;
  appfw::NullLogger log;
  std::vector<std::string> captured;
  cli.registerCommand("echo", "", [&](const std::vector<std::string>& args, appfw::ILogger&) {
    captured = args;
    return 0;
  });
  run(cli, log, {"app", "echo", "one", "two"});
  EXPECT_EQ(captured, std::vector<std::string>({"one", "two"}));
}

TEST(Cli, NoArgsRunsDefaultRunCommand) {
  appfw::CliApp cli;
  appfw::NullLogger log;
  bool ran = false;
  cli.registerCommand("run", "", [&](const std::vector<std::string>&, appfw::ILogger&) {
    ran = true;
    return 7;
  });
  EXPECT_EQ(run(cli, log, {"app"}), 7);
  EXPECT_TRUE(ran);
}

TEST(Cli, UnknownCommandReturnsTwo) {
  appfw::CliApp cli;
  appfw::NullLogger log;
  cli.registerCommand("run", "", [](const std::vector<std::string>&, appfw::ILogger&) { return 0; });
  EXPECT_EQ(run(cli, log, {"app", "nope"}), 2);
}

TEST(Cli, HelpFlagReturnsZero) {
  appfw::CliApp cli;
  appfw::NullLogger log;
  cli.registerCommand("run", "", [](const std::vector<std::string>&, appfw::ILogger&) { return 0; });
  EXPECT_EQ(run(cli, log, {"app", "--help"}), 0);
  EXPECT_EQ(run(cli, log, {"app", "-h"}), 0);
  EXPECT_EQ(run(cli, log, {"app", "help"}), 0);
}
