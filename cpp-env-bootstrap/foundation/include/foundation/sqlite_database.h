#pragma once

// SQLite 连接抽象：公开接口不暴露 sqlite3*，第三方仅在 foundation/src 内部出现。
// 关闭 APPFW_USE_SQLITE 时 createSqliteDatabase 返回 nullptr 并报告 "disabled"（桩）。

#include <foundation/foundation_api.h>
#include <foundation/result.h>
#include <foundation/sql.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace appfw {

class APPFW_API ISqliteDatabase {
 public:
  virtual ~ISqliteDatabase() = default;

  // 执行无参数、无返回行的语句（DDL / 多语句）。支持以 ; 分隔的多条语句。
  virtual bool exec(std::string_view sql, Error& error) = 0;

  // 执行带位置参数的语句，返回受影响行数（changes）。单条语句。
  virtual bool execute(std::string_view sql, const SqlParams& params,
                       int64_t& changes, Error& error) = 0;

  // 执行带位置参数的查询，返回全部行；出错返回 Error。
  virtual Result<std::vector<SqlRow>> query(std::string_view sql,
                                            const SqlParams& params) = 0;
};

// 打开（不存在则创建）SQLite 数据库文件。失败返回 nullptr 且 error 有值。
// 内部串行化访问（连接级互斥），可在多线程下调用；busy_timeout 5000ms。
APPFW_API std::unique_ptr<ISqliteDatabase> createSqliteDatabase(
    const std::string& path, Error& error);

}  // namespace appfw
