#pragma once
#include <foundation/foundation_api.h>
#include <memory>
#include <string>
#include <string_view>

namespace appfw {

// 配置接口：实现由 Composition Root 注入
class IConfig {
public:
  virtual ~IConfig() = default;
  virtual std::string getString(std::string_view key, std::string_view def = "") = 0;
  virtual int getInt(std::string_view key, int def = 0) = 0;
  virtual bool getBool(std::string_view key, bool def = false) = 0;
};

// 默认实现：内存 map（测试/默认场景）
class APPFW_API MapConfig final : public IConfig {
public:
  MapConfig();
  ~MapConfig();
  // 用户声明了析构函数会抑制隐式移动；这里显式恢复（底层是 unique_ptr，可移动）。
  // 拷贝仍禁止：配置对象语义上是唯一所有权。
  MapConfig(const MapConfig&) = delete;
  MapConfig& operator=(const MapConfig&) = delete;
  MapConfig(MapConfig&&) = default;
  MapConfig& operator=(MapConfig&&) = default;
  std::string getString(std::string_view key, std::string_view def = "") override;
  int getInt(std::string_view key, int def = 0) override;
  bool getBool(std::string_view key, bool def = false) override;
  void set(std::string_view key, std::string_view value);
  bool loadFromFile(std::string_view path);   // 简单 key=value 格式
  void clear();
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace appfw
