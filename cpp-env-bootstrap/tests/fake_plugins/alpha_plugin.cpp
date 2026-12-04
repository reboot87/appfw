#include <foundation/plugin.h>
#include <foundation/plugin_export.h>
#include <fstream>
#include <string>

// 生命周期测试用假插件：无依赖。把 "alpha:<phase>" 追加到 test.order_file，
// phase ∈ {init, shutdown, destroy}，宿主据此断言各阶段调用顺序与次数。
class AlphaPlugin : public appfw::IPlugin {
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
      f << "alpha:" << phase << "\n";
    }
  }
  std::string order_file_;
  appfw::PluginInfo info_{"alpha", "1.0.0", {}};
};

PLUGIN_REGISTER(AlphaPlugin, "alpha", "1.0.0")
