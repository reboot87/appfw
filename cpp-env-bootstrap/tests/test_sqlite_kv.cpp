#include <foundation/kv_store.h>
#include <foundation/id.h>
#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

class TempDir {
 public:
  TempDir()
      : path_(std::filesystem::temp_directory_path() /
              ("appfw_kv_" + appfw::newUuid())) {
    std::error_code ec;
    std::filesystem::create_directories(path_, ec);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  const std::filesystem::path& path() const { return path_; }
  std::string dbPath() const { return (path_ / "kv.db").string(); }

 private:
  std::filesystem::path path_;
};

#if defined(APPFW_HAS_SQLITE)
constexpr bool kSqliteEnabled = true;
#else
constexpr bool kSqliteEnabled = false;
#endif

#define REQUIRE_STORE_OR_SKIP(store, error)                         \
  if (!kSqliteEnabled) {                                            \
    EXPECT_EQ((store), nullptr);                                    \
    EXPECT_NE((error).message.find("disabled"), std::string::npos); \
    return;                                                         \
  }                                                                 \
  ASSERT_NE((store), nullptr) << (error).message

void putValue(appfw::IKvStore& store, const std::string& key,
              const std::string& value) {
  appfw::Error error;
  EXPECT_TRUE(store.put(key, value, error)) << error.message;
}

}  // namespace

TEST(KvStore, SqlitePutGetRoundTrip) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
  REQUIRE_STORE_OR_SKIP(store, error);

  const std::string binary("\x00\x01\xff\x80", 4);
  const std::string chinese("\xe4\xb8\xad\xe6\x96\x87", 6);
  putValue(*store, "text", "hello");
  putValue(*store, "binary", binary);
  putValue(*store, "chinese", chinese);
  putValue(*store, "empty", "");

  const auto text = store->get("text");
  const auto storedBinary = store->get("binary");
  const auto storedChinese = store->get("chinese");
  const auto storedEmpty = store->get("empty");
  ASSERT_TRUE(text.ok()) << text.error().message;
  ASSERT_TRUE(storedBinary.ok()) << storedBinary.error().message;
  ASSERT_TRUE(storedChinese.ok()) << storedChinese.error().message;
  ASSERT_TRUE(storedEmpty.ok()) << storedEmpty.error().message;
  EXPECT_EQ(text.value(), "hello");
  EXPECT_EQ(storedBinary.value(), binary);
  EXPECT_EQ(storedChinese.value(), chinese);
  EXPECT_TRUE(storedEmpty.value().empty());
}

TEST(KvStore, SqlitePutOverwritesExistingKey) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
  REQUIRE_STORE_OR_SKIP(store, error);

  putValue(*store, "key", "first");
  putValue(*store, "key", "second");
  const auto value = store->get("key");
  ASSERT_TRUE(value.ok()) << value.error().message;
  EXPECT_EQ(value.value(), "second");
}

TEST(KvStore, SqliteGetMissingReportsNotFound) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
  REQUIRE_STORE_OR_SKIP(store, error);

  const auto value = store->get("missing");
  ASSERT_FALSE(value.ok());
  EXPECT_NE(value.error().message.find("not found"), std::string::npos);
}

TEST(KvStore, SqliteContainsAndRemove) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
  REQUIRE_STORE_OR_SKIP(store, error);

  bool exists = true;
  ASSERT_TRUE(store->contains("key", exists, error)) << error.message;
  EXPECT_FALSE(exists);

  putValue(*store, "key", "value");
  ASSERT_TRUE(store->contains("key", exists, error)) << error.message;
  EXPECT_TRUE(exists);

  bool removed = false;
  ASSERT_TRUE(store->remove("key", removed, error)) << error.message;
  EXPECT_TRUE(removed);

  removed = true;
  ASSERT_TRUE(store->remove("key", removed, error)) << error.message;
  EXPECT_FALSE(removed);

  EXPECT_FALSE(store->get("key").ok());
}

TEST(KvStore, SqliteListFiltersByPrefixAndSorts) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
  REQUIRE_STORE_OR_SKIP(store, error);

  for (const char* key : {"a", "ab", "abc", "b", "beta"}) putValue(*store, key, "v");

  std::vector<appfw::KvEntry> filtered;
  ASSERT_TRUE(store->list("ab", filtered, error)) << error.message;
  ASSERT_EQ(filtered.size(), 2u);
  EXPECT_EQ(filtered[0].key, "ab");
  EXPECT_EQ(filtered[1].key, "abc");

  std::vector<appfw::KvEntry> all;
  ASSERT_TRUE(store->list("", all, error)) << error.message;
  ASSERT_EQ(all.size(), 5u);
  EXPECT_EQ(all[0].key, "a");
  EXPECT_EQ(all[1].key, "ab");
  EXPECT_EQ(all[2].key, "abc");
  EXPECT_EQ(all[3].key, "b");
  EXPECT_EQ(all[4].key, "beta");
}

TEST(KvStore, SqliteClearEmptiesStore) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
  REQUIRE_STORE_OR_SKIP(store, error);

  putValue(*store, "one", "1");
  putValue(*store, "two", "2");
  ASSERT_TRUE(store->clear(error)) << error.message;

  std::vector<appfw::KvEntry> entries;
  ASSERT_TRUE(store->list("", entries, error)) << error.message;
  EXPECT_TRUE(entries.empty());
  EXPECT_FALSE(store->get("one").ok());
}

TEST(KvStore, SqlitePersistsAcrossReopen) {
  TempDir dir;
  {
    appfw::Error error;
    const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
    REQUIRE_STORE_OR_SKIP(store, error);
    putValue(*store, "persistent", "value");
  }
  {
    appfw::Error error;
    const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
    REQUIRE_STORE_OR_SKIP(store, error);
    const auto value = store->get("persistent");
    ASSERT_TRUE(value.ok()) << value.error().message;
    EXPECT_EQ(value.value(), "value");
  }
}

TEST(KvStore, SqliteRejectsDirectoryAsDatabasePath) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.path().string(), error);
  if (!kSqliteEnabled) {
    EXPECT_EQ(store, nullptr);
    EXPECT_NE(error.message.find("disabled"), std::string::npos);
    return;
  }
  EXPECT_EQ(store, nullptr);
  EXPECT_FALSE(error.message.empty());
  EXPECT_NE(error.message.find("directory"), std::string::npos);
}

TEST(KvStore, MemoryBasicBehavior) {
  const auto store = appfw::createMemoryKvStore();
  ASSERT_NE(store, nullptr);

  appfw::Error error;
  ASSERT_TRUE(store->put("a", "1", error)) << error.message;
  ASSERT_TRUE(store->put("b", "2", error)) << error.message;
  ASSERT_TRUE(store->put("b", "22", error)) << error.message;

  const auto a = store->get("a");
  const auto b = store->get("b");
  ASSERT_TRUE(a.ok()) << a.error().message;
  ASSERT_TRUE(b.ok()) << b.error().message;
  EXPECT_EQ(a.value(), "1");
  EXPECT_EQ(b.value(), "22");
  EXPECT_FALSE(store->get("missing").ok());

  bool exists = false;
  ASSERT_TRUE(store->contains("a", exists, error)) << error.message;
  EXPECT_TRUE(exists);

  bool removed = false;
  ASSERT_TRUE(store->remove("a", removed, error)) << error.message;
  EXPECT_TRUE(removed);
  removed = true;
  ASSERT_TRUE(store->remove("a", removed, error)) << error.message;
  EXPECT_FALSE(removed);

  std::vector<appfw::KvEntry> entries;
  ASSERT_TRUE(store->list("", entries, error)) << error.message;
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].key, "b");
  EXPECT_EQ(entries[0].value, "22");

  ASSERT_TRUE(store->clear(error)) << error.message;
  ASSERT_TRUE(store->list("", entries, error)) << error.message;
  EXPECT_TRUE(entries.empty());
}

TEST(KvStore, SqliteConcurrentAccess) {
  TempDir dir;
  appfw::Error error;
  const auto store = appfw::createSqliteKvStore(dir.dbPath(), error);
  REQUIRE_STORE_OR_SKIP(store, error);

  constexpr int kThreads = 4;
  constexpr int kPerThread = 100;
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&store, &failures, t]() {
      for (int i = 0; i < kPerThread; ++i) {
        const std::string key =
            "thread" + std::to_string(t) + "-" + std::to_string(i);
        const std::string value = "value-" + std::to_string(i);
        appfw::Error putError;
        if (!store->put(key, value, putError)) {
          ++failures;
          continue;
        }
        const auto got = store->get(key);
        if (!got.ok() || got.value() != value) ++failures;
      }
    });
  }
  for (auto& thread : threads) thread.join();

  EXPECT_EQ(failures.load(), 0);
  std::vector<appfw::KvEntry> entries;
  ASSERT_TRUE(store->list("", entries, error)) << error.message;
  EXPECT_EQ(entries.size(), static_cast<std::size_t>(kThreads * kPerThread));
}
