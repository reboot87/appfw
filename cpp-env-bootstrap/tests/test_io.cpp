#include <foundation/file_utils.h>
#include <foundation/line_index.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
std::filesystem::path tempPath(const std::string& name) {
  return std::filesystem::temp_directory_path() / name;
}
void writeFile(const std::filesystem::path& p, const std::string& content) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}
std::string readFile(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
} // namespace

// ===== file_utils =====
TEST(FileUtils, EnsureDirectoryCreatesNested) {
  const auto base = tempPath("appfw_io");
  const auto dir = base / "nested" / "deep";
  std::error_code ec;
  std::filesystem::remove_all(base, ec);
  EXPECT_TRUE(appfw::ensureDirectory(dir.string()));
  EXPECT_TRUE(std::filesystem::is_directory(dir));
  EXPECT_TRUE(appfw::ensureDirectory(dir.string())); // 已存在也算成功
  std::filesystem::remove_all(base, ec);
}

TEST(FileUtils, AtomicWriteReadBackAndOverwrite) {
  const auto p = tempPath("appfw_atomic.txt");
  ASSERT_TRUE(appfw::atomicWrite(p.string(), "hello"));
  EXPECT_EQ(appfw::fileSize(p.string()), 5u);
  EXPECT_EQ(readFile(p), "hello");

  ASSERT_TRUE(appfw::atomicWrite(p.string(), "world!")); // 覆盖已存在
  EXPECT_EQ(appfw::fileSize(p.string()), 6u);
  EXPECT_EQ(readFile(p), "world!");

  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(FileUtils, FileSizeMissingIsZero) {
  EXPECT_EQ(appfw::fileSize(tempPath("appfw_no_such_file.bin").string()), 0u);
}

// ===== line_index =====
TEST(LineIndex, SmallFile) {
  const auto p = tempPath("appfw_li_small.txt");
  writeFile(p, "a\nb\nc\n");
  appfw::LineIndex idx;
  ASSERT_TRUE(idx.open(p.string()));
  EXPECT_EQ(idx.lineCount(), 3u);
  EXPECT_EQ(idx.getLines(0, 10), (std::vector<std::string>{"a", "b", "c"}));
  EXPECT_EQ(idx.getLines(1, 1), (std::vector<std::string>{"b"}));
  EXPECT_TRUE(idx.getLines(3, 1).empty()); // 越界
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(LineIndex, NoTrailingNewline) {
  const auto p = tempPath("appfw_li_noeol.txt");
  writeFile(p, "a\nb");
  appfw::LineIndex idx;
  ASSERT_TRUE(idx.open(p.string()));
  EXPECT_EQ(idx.lineCount(), 2u);
  EXPECT_EQ(idx.getLines(0, 10), (std::vector<std::string>{"a", "b"}));
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(LineIndex, EmptyFile) {
  const auto p = tempPath("appfw_li_empty.txt");
  writeFile(p, "");
  appfw::LineIndex idx;
  ASSERT_TRUE(idx.open(p.string()));
  EXPECT_EQ(idx.lineCount(), 0u);
  EXPECT_TRUE(idx.getLines(0, 5).empty());
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(LineIndex, SingleLineNoNewline) {
  const auto p = tempPath("appfw_li_single.txt");
  writeFile(p, "hello");
  appfw::LineIndex idx;
  ASSERT_TRUE(idx.open(p.string()));
  EXPECT_EQ(idx.lineCount(), 1u);
  EXPECT_EQ(idx.getLines(0, 1), (std::vector<std::string>{"hello"}));
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(LineIndex, CrlfStripped) {
  const auto p = tempPath("appfw_li_crlf.txt");
  writeFile(p, "a\r\nb\r\n");
  appfw::LineIndex idx;
  ASSERT_TRUE(idx.open(p.string()));
  EXPECT_EQ(idx.lineCount(), 2u);
  EXPECT_EQ(idx.getLines(0, 2), (std::vector<std::string>{"a", "b"}));
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(LineIndex, VeryLongLine) {
  const auto p = tempPath("appfw_li_longline.txt");
  const std::string longLine(1 << 20, 'x'); // 1MB 单行
  writeFile(p, "start\n" + longLine + "\nend\n");
  appfw::LineIndex idx;
  ASSERT_TRUE(idx.open(p.string()));
  EXPECT_EQ(idx.lineCount(), 3u);
  const auto mid = idx.getLines(1, 1);
  ASSERT_EQ(mid.size(), 1u);
  EXPECT_EQ(mid[0].size(), static_cast<std::size_t>(1 << 20));
  EXPECT_EQ(idx.getLines(2, 1)[0], "end");
  std::error_code ec;
  std::filesystem::remove(p, ec);
}

TEST(LineIndex, OpenMissingFails) {
  appfw::LineIndex idx;
  EXPECT_FALSE(idx.open(tempPath("appfw_li_missing.log").string()));
  EXPECT_EQ(idx.lineCount(), 0u);
}

TEST(LineIndex, LargeFileOver100MB) {
  const auto p = tempPath("appfw_li_large.log");
  const int kLines = 1000000;
  {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.is_open());
    const std::string padding(100, 'P');
    for (int i = 0; i < kLines; ++i) out << "line " << i << " " << padding << "\n";
  }
  ASSERT_GT(appfw::fileSize(p.string()), 100ull * 1024 * 1024);

  appfw::LineIndex idx;
  ASSERT_TRUE(idx.open(p.string()));
  ASSERT_EQ(idx.lineCount(), static_cast<std::size_t>(kLines));

  const auto first = idx.getLines(0, 1);
  ASSERT_EQ(first.size(), 1u);
  EXPECT_EQ(first[0].rfind("line 0 ", 0), 0u);

  const auto last = idx.getLines(kLines - 1, 1);
  ASSERT_EQ(last.size(), 1u);
  EXPECT_EQ(last[0].rfind("line " + std::to_string(kLines - 1) + " ", 0), 0u);

  const auto mid = idx.getLines(500000, 1);
  ASSERT_EQ(mid.size(), 1u);
  EXPECT_EQ(mid[0].rfind("line 500000 ", 0), 0u);

  idx.close();
  std::error_code ec;
  std::filesystem::remove(p, ec);
}
