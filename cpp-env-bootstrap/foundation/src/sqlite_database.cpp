#include <foundation/sqlite_database.h>

#include "sqlite_handle.h"

#ifdef APPFW_HAS_SQLITE
#include <sqlite3.h>
#endif

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace appfw {

#ifdef APPFW_HAS_SQLITE

namespace {

std::string lastError(sqlite3* db) {
  return std::string("sqlite: ") + sqlite3_errmsg(db);
}

void bindParam(sqlite3_stmt* stmt, int index, const SqlValue& v) {
  if (v.isNull()) {
    sqlite3_bind_null(stmt, index);
  } else if (v.isInt()) {
    sqlite3_bind_int64(stmt, index, v.asInt());
  } else if (v.isDouble()) {
    sqlite3_bind_double(stmt, index, v.asDouble());
  } else if (v.isText()) {
    const std::string& s = v.asText();
    sqlite3_bind_text(stmt, index, s.c_str(), static_cast<int>(s.size()),
                      SQLITE_TRANSIENT);
  } else if (v.isBlob()) {
    const std::vector<uint8_t>& b = v.asBlob();
    sqlite3_bind_blob(stmt, index, b.data(), static_cast<int>(b.size()),
                      SQLITE_TRANSIENT);
  }
}

SqlValue columnValue(sqlite3_stmt* stmt, int col) {
  switch (sqlite3_column_type(stmt, col)) {
    case SQLITE_INTEGER:
      return SqlValue(sqlite3_column_int64(stmt, col));
    case SQLITE_FLOAT:
      return SqlValue(sqlite3_column_double(stmt, col));
    case SQLITE_TEXT: {
      const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, col));
      const int bytes = sqlite3_column_bytes(stmt, col);
      return SqlValue(std::string(text == nullptr ? "" : text,
                                  static_cast<std::size_t>(bytes < 0 ? 0 : bytes)));
    }
    case SQLITE_BLOB: {
      const auto* data = static_cast<const uint8_t*>(sqlite3_column_blob(stmt, col));
      const int bytes = sqlite3_column_bytes(stmt, col);
      const std::size_t n = static_cast<std::size_t>(bytes < 0 ? 0 : bytes);
      std::vector<uint8_t> blob;
      if (data != nullptr && n != 0) blob.assign(data, data + n);
      return SqlValue(std::move(blob));
    }
    case SQLITE_NULL:
    default:
      return SqlValue();
  }
}

class SqliteDatabase final : public ISqliteDatabase {
 public:
  explicit SqliteDatabase(sqlite3* db) : db_(db) {}
  ~SqliteDatabase() override {
    if (db_ != nullptr) {
      sqlite3_close(db_);
      db_ = nullptr;
    }
  }
  SqliteDatabase(const SqliteDatabase&) = delete;
  SqliteDatabase& operator=(const SqliteDatabase&) = delete;

  sqlite3* handle() { return db_; }

  bool exec(std::string_view sql, Error& error) override {
    std::lock_guard<std::mutex> lock(mutex_);
    char* message = nullptr;
    const std::string sqlStr(sql);
    const int rc = sqlite3_exec(db_, sqlStr.c_str(), nullptr, nullptr, &message);
    if (rc != SQLITE_OK) {
      error = Error{std::string("sqlite: ") +
                    (message != nullptr ? message : sqlite3_errmsg(db_))};
      sqlite3_free(message);
      return false;
    }
    sqlite3_free(message);
    return true;
  }

  bool execute(std::string_view sql, const SqlParams& params, int64_t& changes,
               Error& error) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const std::string sqlStr(sql);
    int rc = sqlite3_prepare_v2(db_, sqlStr.c_str(), -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
      error = Error{lastError(db_)};
      return false;
    }
    for (std::size_t i = 0; i < params.size(); ++i) {
      bindParam(stmt, static_cast<int>(i) + 1, params[i]);
    }
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
      error = Error{lastError(db_)};
      return false;
    }
    changes = static_cast<int64_t>(sqlite3_changes(db_));
    return true;
  }

  Result<std::vector<SqlRow>> query(std::string_view sql,
                                    const SqlParams& params) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    const std::string sqlStr(sql);
    int rc = sqlite3_prepare_v2(db_, sqlStr.c_str(), -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
      return Error{lastError(db_)};
    }
    for (std::size_t i = 0; i < params.size(); ++i) {
      bindParam(stmt, static_cast<int>(i) + 1, params[i]);
    }

    std::vector<SqlRow> rows;
    while (true) {
      rc = sqlite3_step(stmt);
      if (rc == SQLITE_DONE) break;
      if (rc != SQLITE_ROW) {
        const std::string message = lastError(db_);
        sqlite3_finalize(stmt);
        return Error{message};
      }
      const int count = sqlite3_column_count(stmt);
      SqlRow row;
      row.reserve(static_cast<std::size_t>(count < 0 ? 0 : count));
      for (int c = 0; c < count; ++c) {
        row.push_back(columnValue(stmt, c));
      }
      rows.push_back(std::move(row));
    }
    sqlite3_finalize(stmt);
    return rows;
  }

 private:
  mutable std::mutex mutex_;
  sqlite3* db_ = nullptr;
};

}  // namespace

std::unique_ptr<ISqliteDatabase> createSqliteDatabase(const std::string& path,
                                                      Error& error) {
  std::error_code ec;
  if (std::filesystem::is_directory(path, ec)) {
    error = Error{"sqlite: database path is a directory: " + path};
    return nullptr;
  }

  sqlite3* db = nullptr;
  const int openRc = sqlite3_open_v2(
      path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
  if (openRc != SQLITE_OK) {
    error = Error{std::string("sqlite: cannot open database: ") +
                  (db != nullptr ? sqlite3_errmsg(db) : "out of memory")};
    if (db != nullptr) sqlite3_close(db);
    return nullptr;
  }

  sqlite3_busy_timeout(db, 5000);
  char* message = nullptr;
  const int rc = sqlite3_exec(db, "PRAGMA foreign_keys = ON", nullptr, nullptr,
                              &message);
  if (rc != SQLITE_OK) {
    error = Error{std::string("sqlite: cannot enable foreign keys: ") +
                  (message != nullptr ? message : sqlite3_errmsg(db))};
    sqlite3_free(message);
    sqlite3_close(db);
    return nullptr;
  }
  sqlite3_free(message);
  return std::make_unique<SqliteDatabase>(db);
}

namespace internal {

sqlite3* dbHandle(ISqliteDatabase& db) {
  auto* concrete = dynamic_cast<SqliteDatabase*>(&db);
  return concrete != nullptr ? concrete->handle() : nullptr;
}

}  // namespace internal

#else  // 桩：无 SQLite，功能不可用但保证可编译。

std::unique_ptr<ISqliteDatabase> createSqliteDatabase(
    const std::string& /*path*/, Error& error) {
  error = Error{"SQLite support is disabled"};
  return nullptr;
}

namespace internal {

sqlite3* dbHandle(ISqliteDatabase& /*db*/) { return nullptr; }

}  // namespace internal

#endif

}  // namespace appfw
