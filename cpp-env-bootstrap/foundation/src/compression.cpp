#include <foundation/compression.h>
#include <foundation/id.h>

#ifdef APPFW_HAS_ZLIB
#include <zlib.h>
#endif
#ifdef APPFW_HAS_MINIZ
#include <miniz.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace appfw {

namespace {

namespace fs = std::filesystem;

#ifdef APPFW_HAS_ZLIB
constexpr std::size_t kChunkSize = 64 * 1024;
#endif

#ifdef APPFW_HAS_MINIZ
// 同目录临时文件 + rename，失败清理临时文件，不破坏已存在的目标。
bool writeAtomic(const std::string& path, std::string_view content, const char* what,
                 Error& error) {
  const fs::path target(path);
  std::error_code ec;
  if (target.has_parent_path()) {
    fs::create_directories(target.parent_path(), ec);
    if (ec) {
      error = Error{std::string(what) + ": cannot create parent directory: " +
                    target.parent_path().string()};
      return false;
    }
  }

  fs::path tmp = target;
  tmp += ".tmp-" + newUuid();
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      error = Error{std::string(what) + ": cannot create temporary file: " +
                    tmp.string()};
      return false;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    if (!out) {
      out.close();
      fs::remove(tmp, ec);
      error = Error{std::string(what) + ": failed to write temporary file"};
      return false;
    }
  }

  fs::rename(tmp, target, ec);
  if (ec) {
    std::error_code cleanup;
    fs::remove(tmp, cleanup);
    error = Error{std::string(what) + ": failed to replace target " + path +
                  ": " + ec.message()};
    return false;
  }
  return true;
}

bool readWholeFile(const std::string& path, std::string& out, const char* what,
                   Error& error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = Error{std::string(what) + ": cannot open file: " + path};
    return false;
  }
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  if (in.bad()) {
    error = Error{std::string(what) + ": failed to read file: " + path};
    return false;
  }
  return true;
}

#endif  // APPFW_HAS_MINIZ

#ifdef APPFW_HAS_ZLIB

constexpr const char* kGzipCompress = "gzip compress";
constexpr const char* kGzipDecompress = "gzip decompress";

struct ZStreamGuard {
  z_stream* stream = nullptr;
  bool compress = false;
  ~ZStreamGuard() {
    if (stream == nullptr) return;
    if (compress) {
      deflateEnd(stream);
    } else {
      inflateEnd(stream);
    }
  }
};

// 流式转换：输入/输出都以 64KiB 块处理，不整体读入内存。
bool gzipTransform(std::istream& in, std::ostream& out, bool compress, int level,
                   Error& error) {
  const char* what = compress ? kGzipCompress : kGzipDecompress;
  z_stream zs{};
  if (compress) {
    const int zlevel = level == -1 ? Z_DEFAULT_COMPRESSION : level;
    if (deflateInit2(&zs, zlevel, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) !=
        Z_OK) {
      error = Error{std::string(what) + ": initialization failed"};
      return false;
    }
  } else {
    if (inflateInit2(&zs, 15 + 32) != Z_OK) {
      error = Error{std::string(what) + ": initialization failed"};
      return false;
    }
  }
  ZStreamGuard guard{&zs, compress};

  std::vector<char> inBuf(kChunkSize);
  std::vector<char> outBuf(kChunkSize);
  bool finished = false;

  while (!finished) {
    in.read(inBuf.data(), static_cast<std::streamsize>(inBuf.size()));
    const std::streamsize got = in.gcount();
    const bool eof = in.eof() || got == 0;
    if (in.bad()) {
      error = Error{std::string(what) + ": failed to read source"};
      return false;
    }

    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(inBuf.data()));
    zs.avail_in = static_cast<uInt>(got);

    for (;;) {
      zs.next_out = reinterpret_cast<Bytef*>(outBuf.data());
      zs.avail_out = static_cast<uInt>(outBuf.size());
      const int flush = compress && eof ? Z_FINISH : Z_NO_FLUSH;
      const int ret = compress ? deflate(&zs, flush) : inflate(&zs, Z_NO_FLUSH);
      const std::size_t produced = outBuf.size() - zs.avail_out;
      if (produced > 0) {
        out.write(outBuf.data(), static_cast<std::streamsize>(produced));
        if (!out) {
          error = Error{std::string(what) + ": failed to write output"};
          return false;
        }
      }

      if (ret == Z_STREAM_END) {
        finished = true;
        break;
      }
      if (ret == Z_OK || ret == Z_BUF_ERROR) {
        if (flush == Z_NO_FLUSH && zs.avail_in == 0 && zs.avail_out != 0) {
          break;  // 需要更多输入
        }
        continue;
      }
      error = Error{std::string(what) +
                    (compress ? ": compression failed (code " : ": corrupt or invalid data (code ") +
                    std::to_string(ret) + ")"};
      return false;
    }

    if (finished) break;
    if (!compress && eof) {
      error = Error{std::string(what) + ": truncated stream"};
      return false;
    }
  }
  return true;
}

bool gzipFile(const std::string& sourcePath, const std::string& targetPath,
              bool compress, Error& error, int level) {
  const char* what = compress ? kGzipCompress : kGzipDecompress;
  std::ifstream in(sourcePath, std::ios::binary);
  if (!in) {
    error = Error{std::string(what) + ": cannot open source: " + sourcePath};
    return false;
  }

  const fs::path target(targetPath);
  std::error_code ec;
  if (target.has_parent_path()) {
    fs::create_directories(target.parent_path(), ec);
    if (ec) {
      error = Error{std::string(what) + ": cannot create parent directory: " +
                    target.parent_path().string()};
      return false;
    }
  }

  fs::path tmp = target;
  tmp += ".tmp-" + newUuid();
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      error = Error{std::string(what) + ": cannot create temporary file: " +
                    tmp.string()};
      return false;
    }
    if (!gzipTransform(in, out, compress, level, error)) {
      out.close();
      fs::remove(tmp, ec);
      return false;
    }
    out.flush();
    if (!out) {
      out.close();
      fs::remove(tmp, ec);
      error = Error{std::string(what) + ": failed to flush temporary file"};
      return false;
    }
  }

  fs::rename(tmp, target, ec);
  if (ec) {
    std::error_code cleanup;
    fs::remove(tmp, cleanup);
    error = Error{std::string(what) + ": failed to replace target " + targetPath +
                  ": " + ec.message()};
    return false;
  }
  return true;
}

#endif  // APPFW_HAS_ZLIB

#ifdef APPFW_HAS_MINIZ

bool normalizeEntryName(const std::string& raw, std::string& normalized,
                        Error& error) {
  std::string name = raw;
  std::replace(name.begin(), name.end(), '\\', '/');
  if (name.empty()) {
    error = Error{"zip: entry name must not be empty"};
    return false;
  }
  if (name.front() == '/') {
    error = Error{"zip: absolute entry name not allowed: " + raw};
    return false;
  }
  if (name.size() >= 2 && std::isalpha(static_cast<unsigned char>(name[0])) &&
      name[1] == ':') {
    error = Error{"zip: drive-qualified entry name not allowed: " + raw};
    return false;
  }
  if (name.find(':') != std::string::npos) {
    error = Error{"zip: entry name must not contain ':': " + raw};
    return false;
  }

  std::size_t pos = 0;
  while (pos <= name.size()) {
    const std::size_t next = name.find('/', pos);
    const std::string segment =
        name.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
    if (segment == "..") {
      error = Error{"zip: parent-directory segment not allowed: " + raw};
      return false;
    }
    if (next == std::string::npos) break;
    pos = next + 1;
  }

  normalized = std::move(name);
  return true;
}

// 将条目名解析到目标根目录内；越界（zip-slip）返回 false。
bool resolveEntryPath(const fs::path& root, const std::string& name, fs::path& dest,
                      Error& error) {
  const fs::path joined = (root / fs::path(name)).lexically_normal();
  std::string rootStr = root.generic_string();
  while (rootStr.size() > 1 && rootStr.back() == '/') rootStr.pop_back();
  const std::string joinedStr = joined.generic_string();
  if (joinedStr.size() <= rootStr.size() ||
      joinedStr.compare(0, rootStr.size(), rootStr) != 0 ||
      joinedStr[rootStr.size()] != '/') {
    error = Error{"zip: entry escapes target directory: " + name};
    return false;
  }
  dest = joined;
  return true;
}

struct ZipReaderGuard {
  mz_zip_archive* archive = nullptr;
  ~ZipReaderGuard() {
    if (archive != nullptr) mz_zip_reader_end(archive);
  }
};

struct ZipWriterGuard {
  mz_zip_archive* archive = nullptr;
  ~ZipWriterGuard() {
    if (archive != nullptr) mz_zip_writer_end(archive);
  }
};

#endif  // APPFW_HAS_MINIZ

}  // namespace

Result<std::string> gzipCompress(std::string_view input, int level) {
#if defined(APPFW_HAS_ZLIB)
  if (level != -1 && (level < 0 || level > 9)) {
    return Error{"gzip compress: invalid level " + std::to_string(level)};
  }
  z_stream zs{};
  if (deflateInit2(&zs, level == -1 ? Z_DEFAULT_COMPRESSION : level, Z_DEFLATED,
                   15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
    return Error{"gzip compress: initialization failed"};
  }
  ZStreamGuard guard{&zs, true};

  std::string output;
  output.reserve(input.size() / 2 + 64);
  std::vector<char> outBuf(kChunkSize);
  std::size_t offset = 0;
  for (;;) {
    if (zs.avail_in == 0 && offset < input.size()) {
      const std::size_t n = std::min(kChunkSize, input.size() - offset);
      zs.next_in =
          reinterpret_cast<Bytef*>(const_cast<char*>(input.data() + offset));
      zs.avail_in = static_cast<uInt>(n);
      offset += n;
    }
    const int flush = offset >= input.size() ? Z_FINISH : Z_NO_FLUSH;
    zs.next_out = reinterpret_cast<Bytef*>(outBuf.data());
    zs.avail_out = static_cast<uInt>(outBuf.size());
    const int ret = deflate(&zs, flush);
    const std::size_t produced = outBuf.size() - zs.avail_out;
    if (produced > 0) output.append(outBuf.data(), produced);
    if (ret == Z_STREAM_END) break;
    if (ret != Z_OK && ret != Z_BUF_ERROR) {
      return Error{"gzip compress: compression failed (code " +
                   std::to_string(ret) + ")"};
    }
    if (flush == Z_FINISH && produced == 0 &&
        zs.avail_out != 0) {
      return Error{"gzip compress: compression did not terminate"};
    }
  }
  return output;
#else
  (void)input;
  (void)level;
  return Error{"gzip compress: support is disabled"};
#endif
}

Result<std::string> gzipDecompress(std::string_view input) {
#if defined(APPFW_HAS_ZLIB)
  z_stream zs{};
  if (inflateInit2(&zs, 15 + 32) != Z_OK) {
    return Error{"gzip decompress: initialization failed"};
  }
  ZStreamGuard guard{&zs, false};

  std::string output;
  std::vector<char> outBuf(kChunkSize);
  std::size_t offset = 0;
  bool finished = false;
  while (!finished) {
    if (zs.avail_in == 0 && offset < input.size()) {
      const std::size_t n = std::min(kChunkSize, input.size() - offset);
      zs.next_in =
          reinterpret_cast<Bytef*>(const_cast<char*>(input.data() + offset));
      zs.avail_in = static_cast<uInt>(n);
      offset += n;
    }
    for (;;) {
      zs.next_out = reinterpret_cast<Bytef*>(outBuf.data());
      zs.avail_out = static_cast<uInt>(outBuf.size());
      const int ret = inflate(&zs, Z_NO_FLUSH);
      const std::size_t produced = outBuf.size() - zs.avail_out;
      if (produced > 0) output.append(outBuf.data(), produced);
      if (ret == Z_STREAM_END) {
        finished = true;
        break;
      }
      if (ret == Z_OK || ret == Z_BUF_ERROR) {
        if (zs.avail_in == 0 && zs.avail_out != 0) break;
        continue;
      }
      return Error{"gzip decompress: corrupt or invalid data (code " +
                   std::to_string(ret) + ")"};
    }
    if (!finished && offset >= input.size()) {
      return Error{"gzip decompress: truncated stream"};
    }
  }
  return output;
#else
  (void)input;
  return Error{"gzip decompress: support is disabled"};
#endif
}

bool gzipCompressFile(const std::string& sourcePath,
                      const std::string& targetPath,
                      Error& error,
                      int level) {
#if defined(APPFW_HAS_ZLIB)
  if (level != -1 && (level < 0 || level > 9)) {
    error = Error{"gzip compress: invalid level " + std::to_string(level)};
    return false;
  }
  return gzipFile(sourcePath, targetPath, true, error, level);
#else
  (void)sourcePath;
  (void)targetPath;
  (void)level;
  error = Error{"gzip compress: support is disabled"};
  return false;
#endif
}

bool gzipDecompressFile(const std::string& sourcePath,
                        const std::string& targetPath,
                        Error& error) {
#if defined(APPFW_HAS_ZLIB)
  return gzipFile(sourcePath, targetPath, false, error, -1);
#else
  (void)sourcePath;
  (void)targetPath;
  error = Error{"gzip decompress: support is disabled"};
  return false;
#endif
}

bool createZip(const std::string& zipPath,
               const std::vector<ZipItem>& items,
               Error& error) {
#if defined(APPFW_HAS_MINIZ)
  mz_zip_archive zip{};
  if (!mz_zip_writer_init_heap(&zip, 0, 0)) {
    error = Error{"zip: failed to initialize archive writer"};
    return false;
  }
  ZipWriterGuard guard{&zip};

  for (const auto& item : items) {
    std::string name;
    if (!normalizeEntryName(item.entryName, name, error)) return false;
    if (item.filePath.empty() == item.data.empty()) {
      error = Error{"zip: item must have exactly one of filePath or data: " + name};
      return false;
    }

    const std::string* payload = &item.data;
    std::string fileContent;
    if (!item.filePath.empty()) {
      if (!readWholeFile(item.filePath, fileContent, "zip", error)) return false;
      payload = &fileContent;
    }

    if (!mz_zip_writer_add_mem(&zip, name.c_str(), payload->data(),
                               payload->size(), MZ_DEFAULT_COMPRESSION)) {
      error = Error{"zip: failed to add entry: " + name};
      return false;
    }
  }

  void* archiveData = nullptr;
  std::size_t archiveSize = 0;
  if (!mz_zip_writer_finalize_heap_archive(&zip, &archiveData, &archiveSize)) {
    error = Error{"zip: failed to finalize archive"};
    return false;
  }
  std::string archive(reinterpret_cast<const char*>(archiveData), archiveSize);
  mz_free(archiveData);
  return writeAtomic(zipPath, archive, "zip", error);
#else
  (void)zipPath;
  (void)items;
  error = Error{"zip: support is disabled"};
  return false;
#endif
}

bool extractZip(const std::string& zipPath,
                const std::string& targetDirectory,
                Error& error) {
#if defined(APPFW_HAS_MINIZ)
  std::string archive;
  if (!readWholeFile(zipPath, archive, "zip", error)) return false;

  mz_zip_archive zip{};
  if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
    error = Error{"zip: failed to read archive: " + zipPath};
    return false;
  }
  ZipReaderGuard guard{&zip};

  std::error_code ec;
  fs::create_directories(targetDirectory, ec);
  if (ec) {
    error = Error{"zip: cannot create target directory: " + targetDirectory};
    return false;
  }
  const fs::path root =
      fs::weakly_canonical(fs::absolute(fs::path(targetDirectory)), ec);
  if (ec) {
    error = Error{"zip: cannot resolve target directory: " + targetDirectory};
    return false;
  }

  struct PendingEntry {
    mz_uint index = 0;
    std::string name;
    fs::path dest;
    bool directory = false;
  };

  const mz_uint count = mz_zip_reader_get_num_files(&zip);
  std::vector<PendingEntry> pending;
  pending.reserve(count);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat stat{};
    if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
      error = Error{"zip: failed to read entry metadata"};
      return false;
    }
    std::string name;
    if (!normalizeEntryName(stat.m_filename, name, error)) return false;
    PendingEntry entry;
    entry.index = i;
    entry.name = name;
    entry.directory =
        stat.m_is_directory || (!name.empty() && name.back() == '/');
    if (!resolveEntryPath(root, name, entry.dest, error)) return false;
    pending.push_back(std::move(entry));
  }

  for (const auto& entry : pending) {
    if (entry.directory) {
      fs::create_directories(entry.dest, ec);
      if (ec) {
        error = Error{"zip: cannot create directory: " + entry.dest.string()};
        return false;
      }
      continue;
    }

    if (entry.dest.has_parent_path()) {
      fs::create_directories(entry.dest.parent_path(), ec);
      if (ec) {
        error = Error{"zip: cannot create directory: " +
                      entry.dest.parent_path().string()};
        return false;
      }
    }

    mz_zip_archive_file_stat stat{};
    if (!mz_zip_reader_file_stat(&zip, entry.index, &stat)) {
      error = Error{"zip: failed to read entry metadata: " + entry.name};
      return false;
    }
    std::string content(static_cast<std::size_t>(stat.m_uncomp_size), '\0');
    if (stat.m_uncomp_size > 0 &&
        !mz_zip_reader_extract_to_mem(&zip, entry.index, &content[0],
                                      content.size(), 0)) {
      error = Error{"zip: failed to extract entry: " + entry.name};
      return false;
    }

    std::ofstream out(entry.dest, std::ios::binary | std::ios::trunc);
    if (!out) {
      error = Error{"zip: cannot create file: " + entry.dest.string()};
      return false;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    if (!out) {
      error = Error{"zip: failed to write file: " + entry.dest.string()};
      return false;
    }
  }
  return true;
#else
  (void)zipPath;
  (void)targetDirectory;
  error = Error{"zip: support is disabled"};
  return false;
#endif
}

bool listZip(const std::string& zipPath,
             std::vector<ZipEntryInfo>& entries,
             Error& error) {
#if defined(APPFW_HAS_MINIZ)
  std::string archive;
  if (!readWholeFile(zipPath, archive, "zip", error)) return false;

  mz_zip_archive zip{};
  if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
    error = Error{"zip: failed to read archive: " + zipPath};
    return false;
  }
  ZipReaderGuard guard{&zip};

  entries.clear();
  const mz_uint count = mz_zip_reader_get_num_files(&zip);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat stat{};
    if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
      error = Error{"zip: failed to read entry metadata"};
      return false;
    }
    ZipEntryInfo info;
    info.name = stat.m_filename;
    info.uncompressedBytes = stat.m_uncomp_size;
    info.compressedBytes = stat.m_comp_size;
    info.directory =
        stat.m_is_directory ||
        (!info.name.empty() && info.name.back() == '/');
    entries.push_back(std::move(info));
  }
  return true;
#else
  (void)zipPath;
  (void)entries;
  error = Error{"zip: support is disabled"};
  return false;
#endif
}

}  // namespace appfw
