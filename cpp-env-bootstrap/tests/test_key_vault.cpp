#include <foundation/crypto.h>
#include <foundation/id.h>
#include <foundation/key_vault.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef APPFW_HAS_MBEDTLS

namespace {
namespace fs = std::filesystem;

class TempDirectory {
 public:
  TempDirectory()
      : path_(fs::temp_directory_path() / ("appfw_kv_" + appfw::newUuid())) {
    std::error_code ec;
    fs::create_directories(path_, ec);
  }
  ~TempDirectory() {
    std::error_code ec;
    fs::remove_all(path_, ec);
  }
  const fs::path& path() const { return path_; }
 private:
  fs::path path_;
};

std::string testKey(std::size_t n) {
  std::string key(n, '\0');
  for (std::size_t i = 0; i < n; ++i) key[i] = static_cast<char>(0xA0 + i);
  return key;
}

}  // namespace

TEST(KeyVault, MemoryPutGetRemoveList) {
  auto vault = appfw::createMemoryKeyVault();
  ASSERT_NE(vault, nullptr);

  EXPECT_TRUE(vault->put("db/password", "hunter2"));
  auto got = vault->get("db/password");
  ASSERT_TRUE(got);
  EXPECT_EQ(got.value(), "hunter2");

  EXPECT_FALSE(vault->get("missing"));

  EXPECT_TRUE(vault->put("api/token", "tkn"));
  EXPECT_EQ(vault->list(), (std::vector<std::string>{"api/token", "db/password"}));

  EXPECT_TRUE(vault->remove("db/password"));
  EXPECT_FALSE(vault->get("db/password"));
  EXPECT_FALSE(vault->remove("db/password"));
}

TEST(KeyVault, FileRejectsInvalidMasterKeyLength) {
  TempDirectory dir;
  EXPECT_EQ(appfw::createFileKeyVault((dir.path() / "vault.dat").string(),
                                      std::string(16, '\x01')),
            nullptr);
}

TEST(KeyVault, FilePersistsAcrossReopen) {
  TempDirectory dir;
  const fs::path file = dir.path() / "vault.dat";
  const std::string master = testKey(appfw::kAes256KeySize);

  {
    auto vault = appfw::createFileKeyVault(file.string(), master);
    ASSERT_NE(vault, nullptr);
    EXPECT_TRUE(vault->put("secret/a", "alpha"));
    EXPECT_TRUE(vault->put("secret/b", "beta"));
    EXPECT_TRUE(fs::exists(file));
  }

  auto vault = appfw::createFileKeyVault(file.string(), master);
  ASSERT_NE(vault, nullptr);
  EXPECT_EQ(vault->get("secret/a").value(), "alpha");
  EXPECT_EQ(vault->get("secret/b").value(), "beta");
  EXPECT_EQ(vault->list(), (std::vector<std::string>{"secret/a", "secret/b"}));

  EXPECT_TRUE(vault->remove("secret/a"));
  EXPECT_FALSE(vault->get("secret/a"));

  auto recheck = appfw::createFileKeyVault(file.string(), master);
  EXPECT_FALSE(recheck->get("secret/a"));
  EXPECT_EQ(recheck->get("secret/b").value(), "beta");
}

TEST(KeyVault, FileWrongMasterKeyCannotDecrypt) {
  TempDirectory dir;
  const fs::path file = dir.path() / "vault.dat";
  {
    auto vault = appfw::createFileKeyVault(file.string(),
                                            testKey(appfw::kAes256KeySize));
    ASSERT_NE(vault, nullptr);
    EXPECT_TRUE(vault->put("k", "v"));
  }
  auto vault = appfw::createFileKeyVault(file.string(),
                                          std::string(appfw::kAes256KeySize, '\xff'));
  ASSERT_NE(vault, nullptr);
  EXPECT_FALSE(vault->get("k"));
}

TEST(KeyVault, FileTamperedBlobFails) {
  TempDirectory dir;
  const fs::path file = dir.path() / "vault.dat";
  const std::string master = testKey(appfw::kAes256KeySize);
  {
    auto vault = appfw::createFileKeyVault(file.string(), master);
    ASSERT_NE(vault, nullptr);
    EXPECT_TRUE(vault->put("k", "v"));
  }
  {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << "garbage-not-a-valid-blob-at-all";
  }
  auto vault = appfw::createFileKeyVault(file.string(), master);
  ASSERT_NE(vault, nullptr);
  EXPECT_FALSE(vault->get("k"));
}

#else

TEST(KeyVault, MemoryWorksWithoutCryptoBackend) {
  auto vault = appfw::createMemoryKeyVault();
  ASSERT_NE(vault, nullptr);
  EXPECT_TRUE(vault->put("k", "v"));
  EXPECT_EQ(vault->get("k").value(), "v");
}

#endif
