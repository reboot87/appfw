#pragma once
#include <core/core_api.h>
#include <foundation/log.h>
#include <functional>
#include <ostream>
#include <string>
#include <vector>

namespace appfw {

// 子命令处理函数：args 为子命令之后的参数（不含程序名与子命令名），
// logger 为根 logger。返回进程退出码。
using CliCommand = std::function<int(const std::vector<std::string>& args, appfw::ILogger&)>;

// 极简 CLI 子命令调度器：注册命令 → run(argc, argv) 分发。
// 无参数 → 执行默认命令 "run"（保持 app.exe 直接运行的现有行为）。
// 未知命令 → 打印 help 到 stderr，返回 2。
class CORE_API CliApp {
public:
  void registerCommand(std::string name, std::string help, CliCommand fn);

  // argc/argv：argv[0] 为程序名，argv[1..] 为参数。
  int run(int argc, char** argv, appfw::ILogger& logger);

  void printHelp(std::ostream& os) const;

private:
  struct Entry {
    std::string name;
    std::string help;
    CliCommand fn;
  };
  std::vector<Entry> commands_;
  std::string default_cmd_ = "run";
};

} // namespace appfw
