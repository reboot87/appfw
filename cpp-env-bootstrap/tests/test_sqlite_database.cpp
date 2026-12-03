#include <foundation/sqlite_database.h>
#include <foundation/sql.h>
#include <foundation/kv_store.h>
#include <foundation/id.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace {

class TempDir {
 public:
  TempDir()
      : path_(std::filesystem::temp_directory_path() /
              ("appfw_db_" + appfw::newUuid())) {
    std::error_code ec;
    std::filesystem::create_directories(path_, ec);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  std::string dbPath() const { return (path_ / "test.db").string(); }
  const std::filesystem::path& dir() const { return path_; }

 private:
  std::filesystem::path path_;
};

#if defined(APPFW_HAS_SQLITE)
constexpr bool kSqliteEnabled = true;
#else
constexpr bool kSqliteEnabled = false;
#endif

#define REQUIRE_DB_OR_SKIP(db, error)                          \
  if (!kSqliteEnabled) {                                       \
    EXPECT_EQ((db), nullptr);                                  \
    EXPECT_NE((error).message.find("disabled"),                \
              std::string::npos);                              \
    return;                                                    \
  }                                                            \
  ASSERT_NE((db), nullptr) << (error).message

}  // namespace

TEST(SqliteDatabase, CreateOpensAndExecutesDdl) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);

  ASSERT_TRUE(db->exec("CREATE TABLE t(id INTEGER PRIMARY KEY, v TEXT)", error))
      << error.message;
  auto rows = db->query("SELECT name FROM sqlite_master WHERE type='table'", {});
  ASSERT_TRUE(rows.ok()) << rows.error().message;
  bool found = false;
  for (const auto& row : rows.value()) {
    if (!row.empty() && row[0].asText() == "t") found = true;
  }
  EXPECT_TRUE(found);
}

TEST(SqliteDatabase, ExecuteInsertReturnsChanges) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);
  ASSERT_TRUE(db->exec("CREATE TABLE t(id INTEGER PRIMARY KEY, v TEXT)", error))
      << error.message;

  int64_t changes = 0;
  ASSERT_TRUE(db->execute("INSERT INTO t(id,v) VALUES(?,?)", {1, "a"}, changes,
                          error))
      << error.message;
  EXPECT_EQ(changes, 1);
  ASSERT_TRUE(db->execute("INSERT INTO t(id,v) VALUES(?,?)", {2, "b"}, changes,
                          error))
      << error.message;
  EXPECT_EQ(changes, 1);
}

TEST(SqliteDatabase, QueryReadsAllStorageTypes) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);
  ASSERT_TRUE(db->exec("CREATE TABLE t(i INTEGER, d REAL, s TEXT, b BLOB, n)",
                       error))
      << error.message;

  const std::vector<uint8_t> blob{0x00, 0x01, 0xFF, 0x80};
  int64_t changes = 0;
  ASSERT_TRUE(db->execute("INSERT INTO t(i,d,s,b,n) VALUES(?,?,?,?,?)",
                          {int64_t{42}, 3.5, std::string("hello"), blob, nullptr},
                          changes, error))
      << error.message;

  auto rows = db->query("SELECT i,d,s,b,n FROM t", {});
  ASSERT_TRUE(rows.ok()) << rows.error().message;
  ASSERT_EQ(rows.value().size(), 1u);
  const auto& row = rows.value()[0];
  ASSERT_EQ(row.size(), 5u);
  EXPECT_TRUE(row[0].isInt());
  EXPECT_EQ(row[0].asInt(), 42);
  EXPECT_TRUE(row[1].isDouble());
  EXPECT_DOUBLE_EQ(row[1].asDouble(), 3.5);
  EXPECT_TRUE(row[2].isText());
  EXPECT_EQ(row[2].asText(), "hello");
  EXPECT_TRUE(row[3].isBlob());
  EXPECT_EQ(row[3].asBlob(), blob);
  EXPECT_TRUE(row[4].isNull());
}

TEST(SqliteDatabase, QueryWithBoundParamsFilters) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);
  ASSERT_TRUE(db->exec("CREATE TABLE t(id INTEGER PRIMARY KEY)", error))
      << error.message;
  int64_t changes = 0;
  for (int i = 1; i <= 5; ++i) {
    ASSERT_TRUE(
        db->execute("INSERT INTO t(id) VALUES(?)", {int64_t{i}}, changes, error))
        << error.message;
  }

  auto rows = db->query("SELECT id FROM t WHERE id > ? ORDER BY id", {int64_t{2}});
  ASSERT_TRUE(rows.ok()) << rows.error().message;
  ASSERT_EQ(rows.value().size(), 3u);
  EXPECT_EQ(rows.value()[0][0].asInt(), 3);
  EXPECT_EQ(rows.value()[1][0].asInt(), 4);
  EXPECT_EQ(rows.value()[2][0].asInt(), 5);
}

TEST(SqliteDatabase, ExecuteUpdateAndDeleteChanges) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);
  ASSERT_TRUE(db->exec("CREATE TABLE t(id INTEGER PRIMARY KEY, v TEXT)", error))
      << error.message;
  int64_t changes = 0;
  ASSERT_TRUE(db->execute("INSERT INTO t(id,v) VALUES(1,'a')", {}, changes, error))
      << error.message;

  ASSERT_TRUE(db->execute("UPDATE t SET v=? WHERE id=?", {std::string("x"), 1},
                          changes, error))
      << error.message;
  EXPECT_EQ(changes, 1);

  ASSERT_TRUE(
      db->execute("DELETE FROM t WHERE id=?", {1}, changes, error))
      << error.message;
  EXPECT_EQ(changes, 1);
  ASSERT_TRUE(
      db->execute("DELETE FROM t WHERE id=?", {999}, changes, error))
      << error.message;
  EXPECT_EQ(changes, 0);
}

TEST(SqliteDatabase, BadSqlReportsError) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);
  EXPECT_FALSE(db->exec("THIS IS NOT SQL", error));
  EXPECT_FALSE(error.message.empty());
}

TEST(SqliteDatabase, RejectsDirectoryAsPath) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dir().string(), error);
  if (!kSqliteEnabled) {
    EXPECT_EQ(db, nullptr);
    EXPECT_NE(error.message.find("disabled"), std::string::npos);
    return;
  }
  EXPECT_EQ(db, nullptr);
  EXPECT_NE(error.message.find("directory"), std::string::npos);
}

TEST(SqliteDatabase, KvStoreSharesConnection) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);

  auto kv = appfw::createSqliteKvStore(*db, error);
  ASSERT_NE(kv, nullptr) << error.message;
  ASSERT_TRUE(kv->put("shared", "value", error)) << error.message;

  // 同一连接上直接查 kv 表，确认共享写入可见。
  auto rows = db->query("SELECT value FROM kv WHERE key=?", {std::string("shared")});
  ASSERT_TRUE(rows.ok()) << rows.error().message;
  ASSERT_EQ(rows.value().size(), 1u);
  EXPECT_EQ(rows.value()[0][0].asText(), "value");

  // kv 先于 db 析构不应关闭共享句柄；db 仍可查询。
  kv.reset();
  auto rows2 = db->query("SELECT count(*) FROM kv", {});
  ASSERT_TRUE(rows2.ok()) << rows2.error().message;
  EXPECT_EQ(rows2.value()[0][0].asInt(), 1);
}

TEST(QueryBuilder, SelectAssemblesClauses) {
  auto q = appfw::SqlQuery::select("a, b")
               .from("t")
               .where("a = ?")
               .where("b > ?")
               .orderBy("a DESC")
               .limit(10)
               .offset(5)
               .bind(1)
               .bind(int64_t{20});
  EXPECT_EQ(q.sql(),
            "SELECT a, b FROM t WHERE a = ? AND b > ? ORDER BY a DESC LIMIT 10 "
            "OFFSET 5");
  auto params = q.params();
  ASSERT_EQ(params.size(), 2u);
  EXPECT_EQ(params[0].asInt(), 1);
  EXPECT_EQ(params[1].asInt(), 20);
}

TEST(QueryBuilder, InsertGeneratesPlaceholdersAndBinds) {
  auto q = appfw::SqlQuery::insertInto("t")
               .columns("a, b")
               .values({1, std::string("x")});
  EXPECT_EQ(q.sql(), "INSERT INTO t(a, b) VALUES(?,?)");
  auto params = q.params();
  ASSERT_EQ(params.size(), 2u);
  EXPECT_TRUE(params[0].isInt());
  EXPECT_EQ(params[1].asText(), "x");
}

TEST(QueryBuilder, InsertWithoutColumns) {
  auto q = appfw::SqlQuery::insertInto("t").values({1, 2, 3});
  EXPECT_EQ(q.sql(), "INSERT INTO t VALUES(?,?,?)");
  EXPECT_EQ(q.params().size(), 3u);
}

TEST(QueryBuilder, UpdateAndDeleteBuild) {
  auto upd = appfw::SqlQuery::update("t").set("a = ?").where("id = ?").bind(7).bind(1);
  EXPECT_EQ(upd.sql(), "UPDATE t SET a = ? WHERE id = ?");
  EXPECT_EQ(upd.params().size(), 2u);

  auto del = appfw::SqlQuery::deleteFrom("t").where("id = ?").bind(9);
  EXPECT_EQ(del.sql(), "DELETE FROM t WHERE id = ?");
  EXPECT_EQ(del.params().size(), 1u);
}

TEST(QueryBuilder, RoundTripsThroughDatabase) {
  TempDir dir;
  appfw::Error error;
  auto db = appfw::createSqliteDatabase(dir.dbPath(), error);
  REQUIRE_DB_OR_SKIP(db, error);
  ASSERT_TRUE(db->exec("CREATE TABLE t(id INTEGER PRIMARY KEY, v TEXT)", error))
      << error.message;

  auto ins = appfw::SqlQuery::insertInto("t").columns("id, v").values({1, "a"});
  int64_t changes = 0;
  ASSERT_TRUE(db->execute(ins.sql(), ins.params(), changes, error))
      << error.message;
  EXPECT_EQ(changes, 1);

  auto sel = appfw::SqlQuery::select("v").from("t").where("id = ?").bind(1);
  auto rows = db->query(sel.sql(), sel.params());
  ASSERT_TRUE(rows.ok()) << rows.error().message;
  ASSERT_EQ(rows.value().size(), 1u);
  EXPECT_EQ(rows.value()[0][0].asText(), "a");
}
