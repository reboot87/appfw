#include <foundation/kv_store.h>
#include <foundation/sqlite_database.h>

#ifdef APPFW_HAS_SQLITE
#include <sqlite3.h>
#include "sqlite_handle.h"
#endif

#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace appfw {

#ifdef APPFW_HAS_SQLITE

namespace {

const char* textPtr(std::string_view value) {
  return value.empty() ? "" : value.data();
}

class SqliteKvStore final : public IKvStore {
 public:
  SqliteKvStore(sqlite3* db, bool owns) : db_(db), owns_(owns) {}
  ~SqliteKvStore() override {
    // 仅在独占连接时关闭句柄；共享连接（owns_=false）的生命周期归 ISqliteDatabase。
    if (owns_ && db_ != nullptr) {
      sqlite3_close(db_);
    }
    db_ = nullptr;
  }

  bool put(std::string_view key, std::string_view value, Error& error) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(
        db_,
        "INSERT INTO kv(key,value) VALUES(?1,?2) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value",
        -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }
    sqlite3_bind_text(stmt, 1, textPtr(key), static_cast<int>(key.size()),
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, textPtr(value), static_cast<int>(value.size()),
                      SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }
    return true;
  }

  Result<std::string> get(std::string_view key) const override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, "SELECT value FROM kv WHERE key=?1", -1,
                                &stmt, nullptr);
    if (rc != SQLITE_OK) {
      return Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
    }
    sqlite3_bind_text(stmt, 1, textPtr(key), static_cast<int>(key.size()),
                      SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    if (rc == SQLITE_DONE) {
      sqlite3_finalize(stmt);
      return Error{"key not found"};
    }
    if (rc != SQLITE_ROW) {
      const std::string message = sqlite3_errmsg(db_);
      sqlite3_finalize(stmt);
      return Error{std::string("sqlite: ") + message};
    }
    const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    const int bytes = sqlite3_column_bytes(stmt, 0);
    std::string value(text == nullptr ? "" : text,
                      static_cast<std::size_t>(bytes < 0 ? 0 : bytes));
    sqlite3_finalize(stmt);
    return value;
  }

  bool contains(std::string_view key, bool& exists, Error& error) const override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, "SELECT 1 FROM kv WHERE key=?1", -1, &stmt,
                                nullptr);
    if (rc != SQLITE_OK) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }
    sqlite3_bind_text(stmt, 1, textPtr(key), static_cast<int>(key.size()),
                      SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
      exists = true;
    } else if (rc == SQLITE_DONE) {
      exists = false;
    } else {
      const std::string message = sqlite3_errmsg(db_);
      sqlite3_finalize(stmt);
      error = Error{std::string("sqlite: ") + message};
      return false;
    }
    sqlite3_finalize(stmt);
    return true;
  }

  bool remove(std::string_view key, bool& removed, Error& error) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, "DELETE FROM kv WHERE key=?1", -1, &stmt,
                                nullptr);
    if (rc != SQLITE_OK) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }
    sqlite3_bind_text(stmt, 1, textPtr(key), static_cast<int>(key.size()),
                      SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }
    removed = sqlite3_changes(db_) > 0;
    return true;
  }

  bool list(std::string_view prefix, std::vector<KvEntry>& entries,
            Error& error) const override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, "SELECT key,value FROM kv ORDER BY key", -1,
                                &stmt, nullptr);
    if (rc != SQLITE_OK) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }

    entries.clear();
    bool ok = true;
    while (true) {
      rc = sqlite3_step(stmt);
      if (rc == SQLITE_DONE) break;
      if (rc != SQLITE_ROW) {
        error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
        ok = false;
        break;
      }
      const auto* keyText =
          reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
      const int keyBytes = sqlite3_column_bytes(stmt, 0);
      std::string key(keyText == nullptr ? "" : keyText,
                      static_cast<std::size_t>(keyBytes < 0 ? 0 : keyBytes));
      if (key.compare(0, prefix.size(), prefix) != 0) continue;

      const auto* valueText =
          reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
      const int valueBytes = sqlite3_column_bytes(stmt, 1);
      std::string value(valueText == nullptr ? "" : valueText,
                        static_cast<std::size_t>(valueBytes < 0 ? 0 : valueBytes));
      entries.push_back({std::move(key), std::move(value)});
    }
    sqlite3_finalize(stmt);
    return ok;
  }

  bool clear(Error& error) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, "DELETE FROM kv", -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
      error = Error{std::string("sqlite: ") + sqlite3_errmsg(db_)};
      return false;
    }
    return true;
  }

 private:
  mutable std::mutex mutex_;
  sqlite3* db_ = nullptr;
  bool owns_ = true;
};

}  // namespace

std::unique_ptr<IKvStore> createSqliteKvStore(const std::string& path,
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
  const int rc = sqlite3_exec(
      db,
      "CREATE TABLE IF NOT EXISTS kv("
      "key TEXT PRIMARY KEY, value TEXT NOT NULL)",
      nullptr, nullptr, &message);
  if (rc != SQLITE_OK) {
    error = Error{std::string("sqlite: cannot initialize table: ") +
                  (message != nullptr ? message : sqlite3_errmsg(db))};
    sqlite3_free(message);
    sqlite3_close(db);
    return nullptr;
  }
  sqlite3_free(message);
  return std::make_unique<SqliteKvStore>(db, true);
}

std::unique_ptr<IKvStore> createSqliteKvStore(ISqliteDatabase& db,
                                              Error& error) {
  sqlite3* handle = internal::dbHandle(db);
  if (handle == nullptr) {
    error = Error{"sqlite: cannot obtain database handle"};
    return nullptr;
  }
  char* message = nullptr;
  const int rc = sqlite3_exec(
      handle,
      "CREATE TABLE IF NOT EXISTS kv("
      "key TEXT PRIMARY KEY, value TEXT NOT NULL)",
      nullptr, nullptr, &message);
  if (rc != SQLITE_OK) {
    error = Error{std::string("sqlite: cannot initialize table: ") +
                  (message != nullptr ? message : sqlite3_errmsg(handle))};
    sqlite3_free(message);
    return nullptr;
  }
  sqlite3_free(message);
  // 不接管句柄所有权：db 必须比该 store 存活更久。
  return std::make_unique<SqliteKvStore>(handle, false);
}

#else  // 桩：无 SQLite，功能不可用但保证可编译。

std::unique_ptr<IKvStore> createSqliteKvStore(const std::string& /*path*/,
                                              Error& error) {
  error = Error{"SQLite support is disabled"};
  return nullptr;
}

std::unique_ptr<IKvStore> createSqliteKvStore(ISqliteDatabase& /*db*/,
                                              Error& error) {
  error = Error{"SQLite support is disabled"};
  return nullptr;
}

#endif

}  // namespace appfw
