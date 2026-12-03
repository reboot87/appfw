#include <foundation/compression.h>
#include <foundation/id.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

class TempDir {
 public:
  TempDir()
      : path_(std::filesystem::temp_directory_path() /
              ("appfw_comp_" + appfw::newUuid())) {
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

 private:
  std::filesystem::path path_;
};

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

std::string makeLargeContent() {
  std::string data;
  data.reserve((1u << 20) + 256);
  for (int i = 0; i < 256; ++i) data.push_back(static_cast<char>(i));
  for (int i = 0; i < (1 << 20); ++i) {
    data.push_back(static_cast<char>((i * 37 + 11) & 0xff));
  }
  return data;
}

#if defined(APPFW_HAS_ZLIB)
constexpr bool kGzipEnabled = true;
#else
constexpr bool kGzipEnabled = false;
#endif

#if defined(APPFW_HAS_MINIZ)
constexpr bool kZipEnabled = true;
#else
constexpr bool kZipEnabled = false;
#endif

}  // namespace

TEST(Compression, GzipEmptyRoundTrip) {
  const auto compressed = appfw::gzipCompress("");
  if (!kGzipEnabled) {
    ASSERT_FALSE(compressed.ok());
    EXPECT_NE(compressed.error().message.find("disabled"), std::string::npos);
    return;
  }
  ASSERT_TRUE(compressed.ok()) << compressed.error().message;
  const auto restored = appfw::gzipDecompress(compressed.value());
  ASSERT_TRUE(restored.ok()) << restored.error().message;
  EXPECT_TRUE(restored.value().empty());
}

TEST(Compression, GzipBinaryAndLargeRoundTrip) {
  if (!kGzipEnabled) {
    const auto compressed = appfw::gzipCompress("x");
    ASSERT_FALSE(compressed.ok());
    EXPECT_NE(compressed.error().message.find("disabled"), std::string::npos);
    return;
  }

  std::string binary;
  for (int i = 0; i < 256; ++i) binary.push_back(static_cast<char>(i));
  binary.push_back('\0');
  binary += "\xff\xfe\x80";

  for (const std::string& payload : {binary, makeLargeContent()}) {
    const auto compressed = appfw::gzipCompress(payload);
    ASSERT_TRUE(compressed.ok()) << compressed.error().message;
    const auto restored = appfw::gzipDecompress(compressed.value());
    ASSERT_TRUE(restored.ok()) << restored.error().message;
    EXPECT_EQ(restored.value(), payload);
  }
}

TEST(Compression, GzipOutputHasRfc1952Magic) {
  if (!kGzipEnabled) {
    const auto compressed = appfw::gzipCompress("magic");
    ASSERT_FALSE(compressed.ok());
    return;
  }
  const auto compressed = appfw::gzipCompress("magic header");
  ASSERT_TRUE(compressed.ok()) << compressed.error().message;
  ASSERT_GE(compressed.value().size(), 2u);
  EXPECT_EQ(static_cast<unsigned char>(compressed.value()[0]), 0x1f);
  EXPECT_EQ(static_cast<unsigned char>(compressed.value()[1]), 0x8b);
}

TEST(Compression, GzipDecompressCorruptFails) {
  if (!kGzipEnabled) {
    const auto result = appfw::gzipDecompress("broken");
    ASSERT_FALSE(result.ok());
    EXPECT_NE(result.error().message.find("disabled"), std::string::npos);
    return;
  }

  const auto garbage = appfw::gzipDecompress("this is not a gzip stream");
  ASSERT_FALSE(garbage.ok());
  EXPECT_NE(garbage.error().message.find("gzip"), std::string::npos);

  const auto valid = appfw::gzipCompress(std::string(4096, 'x'));
  ASSERT_TRUE(valid.ok()) << valid.error().message;
  const std::string truncated = valid.value().substr(0, valid.value().size() - 4);
  const auto cut = appfw::gzipDecompress(truncated);
  ASSERT_FALSE(cut.ok());
  EXPECT_NE(cut.error().message.find("decompress"), std::string::npos);
}

TEST(Compression, GzipFileRoundTrip) {
  TempDir dir;
  const std::string content = makeLargeContent();
  const auto source = dir.path() / "source.bin";
  const auto packed = dir.path() / "source.bin.gz";
  const auto restored = dir.path() / "restored.bin";
  writeFile(source, content);

  appfw::Error error;
  const bool compressed = appfw::gzipCompressFile(source.string(), packed.string(), error);
  if (!kGzipEnabled) {
    ASSERT_FALSE(compressed);
    EXPECT_NE(error.message.find("disabled"), std::string::npos);
    return;
  }
  ASSERT_TRUE(compressed) << error.message;
  EXPECT_TRUE(std::filesystem::exists(packed));

  appfw::Error decompressError;
  ASSERT_TRUE(appfw::gzipDecompressFile(packed.string(), restored.string(), decompressError))
      << decompressError.message;
  EXPECT_EQ(readFile(restored), content);
}

TEST(Compression, GzipFileOverwritesExistingTarget) {
  TempDir dir;
  const auto source = dir.path() / "input.txt";
  const auto packed = dir.path() / "input.txt.gz";
  const auto restored = dir.path() / "output.txt";
  const std::string content = "fresh content that must replace the old target";
  writeFile(source, content);
  writeFile(packed, "stale bytes");

  appfw::Error error;
  const bool compressed = appfw::gzipCompressFile(source.string(), packed.string(), error);
  if (!kGzipEnabled) {
    ASSERT_FALSE(compressed);
    EXPECT_NE(error.message.find("disabled"), std::string::npos);
    return;
  }
  ASSERT_TRUE(compressed) << error.message;

  appfw::Error decompressError;
  ASSERT_TRUE(appfw::gzipDecompressFile(packed.string(), restored.string(), decompressError))
      << decompressError.message;
  EXPECT_EQ(readFile(restored), content);
}

TEST(Compression, GzipFileMissingSourceFails) {
  TempDir dir;
  appfw::Error error;
  const auto missing = dir.path() / "does_not_exist.bin";
  const auto target = dir.path() / "target.gz";
  EXPECT_FALSE(appfw::gzipCompressFile(missing.string(), target.string(), error));
  EXPECT_FALSE(error.message.empty());
  EXPECT_FALSE(std::filesystem::exists(target));
}

TEST(Compression, ZipCreateAndListEntries) {
  TempDir dir;
  const std::string fileContent = std::string("\x00\x01\x02payload", 10);
  const auto payload = dir.path() / "payload.bin";
  writeFile(payload, fileContent);

  const auto archive = dir.path() / "archive.zip";
  std::vector<appfw::ZipItem> items;
  items.push_back({"docs/hello.txt", "", "hello"});
  items.push_back({"data/payload.bin", payload.string(), ""});

  appfw::Error error;
  const bool created = appfw::createZip(archive.string(), items, error);
  if (!kZipEnabled) {
    ASSERT_FALSE(created);
    EXPECT_NE(error.message.find("disabled"), std::string::npos);
    return;
  }
  ASSERT_TRUE(created) << error.message;

  std::vector<appfw::ZipEntryInfo> entries;
  appfw::Error listError;
  ASSERT_TRUE(appfw::listZip(archive.string(), entries, listError)) << listError.message;
  ASSERT_EQ(entries.size(), 2u);

  const appfw::ZipEntryInfo* text = nullptr;
  const appfw::ZipEntryInfo* binary = nullptr;
  for (const auto& entry : entries) {
    if (entry.name == "docs/hello.txt") text = &entry;
    if (entry.name == "data/payload.bin") binary = &entry;
  }
  ASSERT_NE(text, nullptr);
  ASSERT_NE(binary, nullptr);
  EXPECT_EQ(text->uncompressedBytes, 5u);
  EXPECT_FALSE(text->directory);
  EXPECT_EQ(binary->uncompressedBytes, fileContent.size());
  EXPECT_GT(binary->compressedBytes, 0u);
  EXPECT_FALSE(binary->directory);
}

TEST(Compression, ZipExtractFilesAndSubdirectories) {
  TempDir dir;
  const auto archive = dir.path() / "archive.zip";
  const std::string binary = std::string("\x00\xff\x10\x20", 4);
  std::vector<appfw::ZipItem> items;
  items.push_back({"top.txt", "", "top level"});
  items.push_back({"nested/dir/inner.bin", "", binary});

  appfw::Error error;
  const bool created = appfw::createZip(archive.string(), items, error);
  if (!kZipEnabled) {
    ASSERT_FALSE(created);
    EXPECT_NE(error.message.find("disabled"), std::string::npos);
    return;
  }
  ASSERT_TRUE(created) << error.message;

  const auto target = dir.path() / "extracted";
  appfw::Error extractError;
  ASSERT_TRUE(appfw::extractZip(archive.string(), target.string(), extractError))
      << extractError.message;
  EXPECT_EQ(readFile(target / "top.txt"), "top level");
  EXPECT_EQ(readFile(target / "nested" / "dir" / "inner.bin"), binary);
}

TEST(Compression, ZipRejectsInvalidEntryNames) {
  TempDir dir;
  const auto archive = dir.path() / "invalid.zip";
  for (const char* name : {"../escape.txt", "/absolute.txt", "C:/drive.txt", ""}) {
    std::vector<appfw::ZipItem> items;
    items.push_back({name, "", "data"});
    appfw::Error error;
    EXPECT_FALSE(appfw::createZip(archive.string(), items, error)) << name;
    EXPECT_FALSE(error.message.empty()) << name;
  }
}

TEST(Compression, ZipExtractMissingArchiveFails) {
  TempDir dir;
  appfw::Error error;
  const auto missing = dir.path() / "missing.zip";
  const auto target = dir.path() / "out";
  EXPECT_FALSE(appfw::extractZip(missing.string(), target.string(), error));
  EXPECT_FALSE(error.message.empty());
}

TEST(Compression, ZipListMissingArchiveFails) {
  TempDir dir;
  std::vector<appfw::ZipEntryInfo> entries;
  appfw::Error error;
  EXPECT_FALSE(appfw::listZip((dir.path() / "missing.zip").string(), entries, error));
  EXPECT_FALSE(error.message.empty());
}
