#include <foundation/plugin.h>
#include <foundation/plugin_export.h>
#include <foundation/config.h>
#include <fstream>
#include <string>

// 加载顺序测试用假插件：依赖 alpha。应在 alpha 之后初始化。
class BetaPlugin : public appfw::IPlugin {
public:
  const appfw::PluginInfo& info() const override { return info_; }
  bool initialize(const appfw::PluginContext& ctx) override {
    const std::string path = ctx.config.getString("test.order_file", "");
    if (!path.empty()) {
      std::ofstream f(path, std::ios::app);
      f << "beta\n";
    }
    return true;
  }
  void shutdown() override {}

private:
  appfw::PluginInfo info_{"beta", "1.0.0", {"alpha"}};
};

PLUGIN_REGISTER(BetaPlugin, "beta", "1.0.0", "alpha")
