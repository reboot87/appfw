#include <core/cli.h>
#include <iostream>
#include <vector>

namespace appfw {

void CliApp::registerCommand(std::string name, std::string help, CliCommand fn) {
  commands_.push_back(Entry{std::move(name), std::move(help), std::move(fn)});
}

void CliApp::printHelp(std::ostream& os) const {
  os << "Usage: app <command> [args]\n\nCommands:\n";
  for (const auto& e : commands_) {
    os << "  " << e.name;
    if (!e.help.empty()) os << "\t" << e.help;
    os << "\n";
  }
}

int CliApp::run(int argc, char** argv, appfw::ILogger& logger) {
  std::vector<std::string> args;
  args.reserve(argc > 0 ? static_cast<size_t>(argc - 1) : 0);
  for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);

  auto findCmd = [this](const std::string& name) -> const Entry* {
    for (const auto& e : commands_) {
      if (e.name == name) return &e;
    }
    return nullptr;
  };

  // 无参数 → 默认命令 "run"（保持 app.exe 直接运行的现有行为）
  if (args.empty()) {
    const Entry* def = findCmd(default_cmd_);
    if (!def) {
      logger.error("default command not registered: " + default_cmd_);
      return 2;
    }
    return def->fn({}, logger);
  }

  const std::string& first = args.front();
  if (first == "-h" || first == "--help" || first == "help") {
    printHelp(std::cout);
    return 0;
  }

  const Entry* e = findCmd(first);
  if (!e) {
    std::cerr << "unknown command: " << first << "\n\n";
    printHelp(std::cerr);
    return 2;
  }
  std::vector<std::string> rest(args.begin() + 1, args.end());
  return e->fn(rest, logger);
}

} // namespace appfw
