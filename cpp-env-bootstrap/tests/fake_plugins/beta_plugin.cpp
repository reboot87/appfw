#include <foundation/plugin.h>
#include <foundation/plugin_export.h>
#include <fstream>
#include <string>

// 生命周期测试用假插件：依赖 alpha。应在 alpha 之后初始化，shutdown/destroy 逆序。
class BetaPlugin : public appfw::IPlugin {
public:
  const appfw::PluginInfo& info() const override { return info_; }
  bool initialize(const appfw::PluginContext& ctx) override {
    order_file_ = ctx.config.getString("test.order_file", "");
    mark("init");
    return true;
  }
  void shutdown() override { mark("shutdown"); }
  void destroy() override { mark("destroy"); }

private:
  void mark(const char* phase) {
    if (!order_file_.empty()) {
      std::ofstream f(order_file_, std::ios::app);
      f << "beta:" << phase << "\n";
    }
  }
  std::string order_file_;
  appfw::PluginInfo info_{"beta", "1.0.0", {"alpha"}};
};

PLUGIN_REGISTER(BetaPlugin, "beta", "1.0.0", "alpha")
