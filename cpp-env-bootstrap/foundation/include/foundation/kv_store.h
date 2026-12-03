#pragma once
#include <foundation/foundation_api.h>
#include <foundation/result.h>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace appfw {

class ISqliteDatabase;  // 前置声明：避免 kv_store.h 传递引入 sqlite_database.h

struct KvEntry { std::string key; std::string value; };

class APPFW_API IKvStore {
 public:
  virtual ~IKvStore() = default;
  virtual bool put(std::string_view key, std::string_view value, Error& error) = 0;
  // 缺失返回 Error{"key not found"}；SQL 错误返回对应消息。
  virtual Result<std::string> get(std::string_view key) const = 0;
  virtual bool contains(std::string_view key, bool& exists, Error& error) const = 0;
  virtual bool remove(std::string_view key, bool& removed, Error& error) = 0;
  // prefix 为空表示全部；按 key 字典序返回。
  virtual bool list(std::string_view prefix,
                    std::vector<KvEntry>& entries,
                    Error& error) const = 0;
  virtual bool clear(Error& error) = 0;
};

// SQLite 后端：打开/建库失败返回 nullptr 且 error 有值。
// 内部用互斥量串行化，支持多线程调用；表结构 kv(key TEXT PRIMARY KEY, value TEXT NOT NULL)。
APPFW_API std::unique_ptr<IKvStore> createSqliteKvStore(const std::string& path,
                                                        Error& error);

// 复用已有数据库连接（不接管句柄所有权），kv 表按需创建。
// db 必须比返回的 store 存活更久；关闭 SQLite 时返回 nullptr 并报 disabled。
APPFW_API std::unique_ptr<IKvStore> createSqliteKvStore(ISqliteDatabase& db,
                                                        Error& error);

// 纯内存后端（无第三方依赖，始终可用）：用于测试或产品降级。
APPFW_API std::unique_ptr<IKvStore> createMemoryKvStore();

} // namespace appfw
