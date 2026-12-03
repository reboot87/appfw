#include <foundation/plugin.h>
#include <foundation/plugin_export.h>
#include <foundation/config.h>
#include <fstream>
#include <string>

// 加载顺序测试用假插件：无依赖。initialize 时把 "alpha" 追加到
// 配置项 test.order_file 指向的文件，宿主据此断言初始化先后。
class AlphaPlugin : public appfw::IPlugin {
public:
  const appfw::PluginInfo& info() const override { return info_; }
  bool initialize(const appfw::PluginContext& ctx) override {
    const std::string path = ctx.config.getString("test.order_file", "");
    if (!path.empty()) {
      std::ofstream f(path, std::ios::app);
      f << "alpha\n";
    }
    return true;
  }
  void shutdown() override {}

private:
  appfw::PluginInfo info_{"alpha", "1.0.0", {}};
};

PLUGIN_REGISTER(AlphaPlugin, "alpha", "1.0.0")
