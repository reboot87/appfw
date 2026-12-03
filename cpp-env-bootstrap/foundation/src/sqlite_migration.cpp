#include <foundation/migration.h>
#include <foundation/sqlite_database.h>
#include <foundation/sql.h>

#ifdef APPFW_HAS_SQLITE
#include <algorithm>
#include <set>
#include <string>
#include <utility>
#include <vector>
#endif

namespace appfw {

#ifdef APPFW_HAS_SQLITE

namespace {

constexpr const char* kVersionTableSql =
    "CREATE TABLE IF NOT EXISTS schema_migrations("
    "version INTEGER PRIMARY KEY, name TEXT NOT NULL, applied_at TEXT NOT NULL)";

bool ensureVersionTable(ISqliteDatabase& db, Error& error) {
  return db.exec(kVersionTableSql, error);
}

}  // namespace

bool runMigrations(ISqliteDatabase& db, const std::vector<Migration>& migrations,
                   Error& error) {
  if (!ensureVersionTable(db, error)) return false;

  auto appliedResult =
      db.query("SELECT version FROM schema_migrations ORDER BY version", {});
  if (!appliedResult.ok()) {
    error = appliedResult.error();
    return false;
  }
  std::set<int> applied;
  for (const auto& row : appliedResult.value()) {
    if (!row.empty()) applied.insert(static_cast<int>(row[0].asInt()));
  }

  std::vector<Migration> sorted = migrations;
  std::sort(sorted.begin(), sorted.end(),
            [](const Migration& a, const Migration& b) {
              return a.version < b.version;
            });

  for (const auto& m : sorted) {
    if (applied.count(m.version) != 0) continue;

    if (!db.exec("BEGIN", error)) return false;

    if (!m.upSql.empty() && !db.exec(m.upSql, error)) {
      Error rollback;
      db.exec("ROLLBACK", rollback);
      error = Error{"migration v" + std::to_string(m.version) + " (" +
                    m.name + ") failed: " + error.message};
      return false;
    }

    int64_t changes = 0;
    if (!db.execute(
            "INSERT INTO schema_migrations(version,name,applied_at) "
            "VALUES(?,?,datetime('now'))",
            {m.version, m.name}, changes, error)) {
      Error rollback;
      db.exec("ROLLBACK", rollback);
      error = Error{"migration v" + std::to_string(m.version) + " (" +
                    m.name + ") record failed: " + error.message};
      return false;
    }

    if (!db.exec("COMMIT", error)) {
      error = Error{"migration v" + std::to_string(m.version) + " (" +
                    m.name + ") commit failed: " + error.message};
      return false;
    }
    applied.insert(m.version);
  }
  return true;
}

Result<std::vector<int>> appliedMigrationVersions(ISqliteDatabase& db) {
  Error error;
  if (!ensureVersionTable(db, error)) return error;

  auto result =
      db.query("SELECT version FROM schema_migrations ORDER BY version", {});
  if (!result.ok()) return result.error();

  std::vector<int> versions;
  versions.reserve(result.value().size());
  for (const auto& row : result.value()) {
    if (!row.empty()) versions.push_back(static_cast<int>(row[0].asInt()));
  }
  return versions;
}

#else  // 桩：无 SQLite，功能不可用但保证可编译。

bool runMigrations(ISqliteDatabase& /*db*/,
                   const std::vector<Migration>& /*migrations*/, Error& error) {
  error = Error{"SQLite support is disabled"};
  return false;
}

Result<std::vector<int>> appliedMigrationVersions(ISqliteDatabase& /*db*/) {
  return Error{"SQLite support is disabled"};
}

#endif

}  // namespace appfw
