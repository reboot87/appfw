#pragma once

// Schema 迁移框架：在已有 SQLite 连接上按版本顺序应用迁移。
// 迁移以 C++ 对象注册（嵌入式 SQL），不依赖外部 .sql 文件或运行时路径配置。

#include <foundation/foundation_api.h>
#include <foundation/result.h>

#include <cstdint>
#include <string>
#include <vector>

namespace appfw {

class ISqliteDatabase;  // 前置声明，避免传递引入 sqlite_database.h

// 一条迁移：version 单调递增且唯一（作为主键），upSql 可为多条以 ; 分隔的语句。
struct Migration {
  int version = 0;
  std::string name;
  std::string upSql;
  std::string downSql;  // 预留：runMigrations 当前不执行降级
};

// 按 version 升序应用所有尚未执行的迁移。
// 自动维护表 schema_migrations(version INTEGER PRIMARY KEY, name TEXT, applied_at TEXT)。
// 每条迁移在独立事务中执行：upSql 成功后写入版本记录并提交；任一步失败则回滚、
// 停止后续迁移，并在 error 中带上版本号、名称与底层错误消息。幂等：重复调用跳过已应用项。
APPFW_API bool runMigrations(ISqliteDatabase& db,
                             const std::vector<Migration>& migrations,
                             Error& error);

// 返回当前已应用的版本号（升序）。库为空时返回空向量。
APPFW_API Result<std::vector<int>> appliedMigrationVersions(ISqliteDatabase& db);

}  // namespace appfw
