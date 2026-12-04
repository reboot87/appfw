#include <foundation/plugin.h>
#include <foundation/plugin_export.h>
#include <fstream>
#include <string>

// V3-8: 一个 DLL 注册多个插件。multi_b 依赖 multi_a，用于验证：
//   1. 一个 DLL 两条目都能初始化，且按依赖顺序（multi_a 先于 multi_b）；
//   2. 清单中某条目 api_version 不匹配时只跳过该条目，其余照常。
// 把 "<name>:<phase>" 追加到 test.order_file，phase ∈ {init, shutdown, destroy}。
namespace {

std::string orderFile(const appfw::PluginContext& ctx) {
  return ctx.config.getString("test.order_file", "");
}

void mark(const std::string& name, const char* phase, const std::string& file) {
  if (!file.empty()) {
    std::ofstream f(file, std::ios::app);
    f << name << ":" << phase << "\n";
  }
}

}  // namespace

class MultiAPlugin : public appfw::IPlugin {
public:
  const appfw::PluginInfo& info() const override { return info_; }
  bool initialize(const appfw::PluginContext& ctx) override {
    file_ = orderFile(ctx);
    mark("multi_a", "init", file_);
    return true;
  }
  void shutdown() override { mark("multi_a", "shutdown", file_); }
  void destroy() override { mark("multi_a", "destroy", file_); }

private:
  std::string file_;
  appfw::PluginInfo info_{"multi_a", "1.0.0", {}};
};

class MultiBPlugin : public appfw::IPlugin {
public:
  const appfw::PluginInfo& info() const override { return info_; }
  bool initialize(const appfw::PluginContext& ctx) override {
    file_ = orderFile(ctx);
    mark("multi_b", "init", file_);
    return true;
  }
  void shutdown() override { mark("multi_b", "shutdown", file_); }
  void destroy() override { mark("multi_b", "destroy", file_); }

private:
  std::string file_;
  appfw::PluginInfo info_{"multi_b", "1.0.0", {"multi_a"}};
};

PLUGIN_ENTRY_BEGIN()
  PLUGIN_ENTRY_ADD(MultiAPlugin, "multi_a", "1.0.0")
  PLUGIN_ENTRY_ADD(MultiBPlugin, "multi_b", "1.0.0", "multi_a")
PLUGIN_ENTRY_END()
