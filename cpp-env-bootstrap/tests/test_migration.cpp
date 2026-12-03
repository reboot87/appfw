#include <foundation/sqlite_database.h>
#include <foundation/migration.h>
#include <foundation/sql.h>
#include <foundation/id.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

namespace {

class TempDir {
 public:
  TempDir()
      : path_(std::filesystem::temp_directory_path() /
              ("appfw_mig_" + appfw::newUuid())) {
    std::error_code ec;
    std::filesystem::create_directories(path_, ec);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  std::string dbPath() const { return (path_ / "m.db").string(); }

 private:
  std::filesystem::path path_;
};

#if defined(APPFW_HAS_SQLITE)
constexpr bool kSqliteEnabled = true;
#else
constexpr bool kSqliteEnabled = false;
#endif

bool tableExists(appfw::ISqliteDatabase& db, const std::string& name) {
  appfw::Error error;
  auto rows = db.query(
      "SELECT name FROM sqlite_master WHERE type='table' AND name=?",
      {name});
  if (!rows.ok()) return false;
  return !rows.value().empty();
}

#define REQUIRE_DB_OR_SKIP(db, error)                          \
  if (!kSqliteEnabled) {                                       \
    EXPECT_EQ((db), nullptr);                                  \
    EXPECT_NE((error).message.find("disabled"),                \
              std::string::npos);                              \
    return;                                                    \
  }                                                            \
  ASSERT_NE((db), nullptr) << (error).message

}  // namespace

TEST(Migration, AppliesPendingMigrations) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);

  std::vector<appfw::Migration> migrations = {
      {1, "create_a", "CREATE TABLE a(id INTEGER PRIMARY KEY)", ""},
      {2, "create_b", "CREATE TABLE b(id INTEGER PRIMARY KEY)", ""},
  };
  ASSERT_TRUE(appfw::runMigrations(*db, migrations, error)) << error.message;

  EXPECT_TRUE(tableExists(*db, "a"));
  EXPECT_TRUE(tableExists(*db, "b"));

  auto applied = appfw::appliedMigrationVersions(*db);
  ASSERT_TRUE(applied.ok()) << applied.error().message;
  EXPECT_EQ(applied.value(), (std::vector<int>{1, 2}));
}

TEST(Migration, IsIdempotentOnReRun) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);

  std::vector<appfw::Migration> migrations = {
      {1, "create_a", "CREATE TABLE a(id INTEGER PRIMARY KEY)", ""},
      {2, "create_b", "CREATE TABLE b(id INTEGER PRIMARY KEY)", ""},
  };
  ASSERT_TRUE(appfw::runMigrations(*db, migrations, error)) << error.message;
  // 再次运行：已应用的跳过，不报错、不重复。
  ASSERT_TRUE(appfw::runMigrations(*db, migrations, error)) << error.message;

  auto applied = appfw::appliedMigrationVersions(*db);
  ASSERT_TRUE(applied.ok()) << applied.error().message;
  EXPECT_EQ(applied.value(), (std::vector<int>{1, 2}));
}

TEST(Migration, SortsOutOfOrderInputByVersion) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);

  // 故意乱序传入，应按 version 升序应用。
  std::vector<appfw::Migration> migrations = {
      {3, "third", "CREATE TABLE c(id INTEGER PRIMARY KEY)", ""},
      {1, "first", "CREATE TABLE a(id INTEGER PRIMARY KEY)", ""},
      {2, "second", "CREATE TABLE b(id INTEGER PRIMARY KEY)", ""},
  };
  ASSERT_TRUE(appfw::runMigrations(*db, migrations, error)) << error.message;

  auto applied = appfw::appliedMigrationVersions(*db);
  ASSERT_TRUE(applied.ok()) << applied.error().message;
  EXPECT_EQ(applied.value(), (std::vector<int>{1, 2, 3}));
}

TEST(Migration, FailureRollsBackAndStops) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);

  std::vector<appfw::Migration> migrations = {
      {1, "ok", "CREATE TABLE a(id INTEGER PRIMARY KEY)", ""},
      {2, "bad", "THIS IS NOT VALID SQL", ""},
      {3, "after", "CREATE TABLE c(id INTEGER PRIMARY KEY)", ""},
  };
  EXPECT_FALSE(appfw::runMigrations(*db, migrations, error));
  EXPECT_NE(error.message.find("v2"), std::string::npos);

  // v1 已提交；v2 失败回滚；v3 因停止未执行。
  EXPECT_TRUE(tableExists(*db, "a"));
  EXPECT_FALSE(tableExists(*db, "c"));

  auto applied = appfw::appliedMigrationVersions(*db);
  ASSERT_TRUE(applied.ok()) << applied.error().message;
  EXPECT_EQ(applied.value(), (std::vector<int>{1}));

  // 修正 v2 后重跑：继续从 v2 开始应用，v1 跳过。
  migrations[1].upSql = "CREATE TABLE b(id INTEGER PRIMARY KEY)";
  ASSERT_TRUE(appfw::runMigrations(*db, migrations, error)) << error.message;
  EXPECT_TRUE(tableExists(*db, "b"));
  EXPECT_TRUE(tableExists(*db, "c"));
  auto applied2 = appfw::appliedMigrationVersions(*db);
  ASSERT_TRUE(applied2.ok()) << applied2.error().message;
  EXPECT_EQ(applied2.value(), (std::vector<int>{1, 2, 3}));
}

TEST(Migration, MultiStatementUpSql) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);

  std::vector<appfw::Migration> migrations = {
      {1, "two_tables",
       "CREATE TABLE x(id INTEGER PRIMARY KEY);"
       "CREATE TABLE y(id INTEGER PRIMARY KEY)",
       ""},
  };
  ASSERT_TRUE(appfw::runMigrations(*db, migrations, error)) << error.message;
  EXPECT_TRUE(tableExists(*db, "x"));
  EXPECT_TRUE(tableExists(*db, "y"));
}

#if !defined(APPFW_HAS_SQLITE)
namespace {
// 桩构建下没有真实数据库，用最小派生对象验证 runMigrations 的 disabled 分支。
struct DummyDb : appfw::ISqliteDatabase {
  bool exec(std::string_view, appfw::Error&) override { return false; }
  bool execute(std::string_view, const appfw::SqlParams&, int64_t&,
               appfw::Error&) override {
    return false;
  }
  appfw::Result<std::vector<appfw::SqlRow>> query(
      std::string_view, const appfw::SqlParams&) override {
    return appfw::Error{"not used"};
  }
};
}  // namespace

TEST(Migration, DisabledReturnsError) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  ASSERT_EQ(db, nullptr);
  EXPECT_NE(error.message.find("disabled"), std::string::npos);

  DummyDb dummy;
  std::vector<appfw::Migration> migrations;
  appfw::Error err;
  EXPECT_FALSE(appfw::runMigrations(dummy, migrations, err));
  EXPECT_NE(err.message.find("disabled"), std::string::npos);

  auto versions = appfw::appliedMigrationVersions(dummy);
  EXPECT_FALSE(versions.ok());
}
#endif
