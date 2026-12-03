#pragma once
#include <foundation/foundation_api.h>
#include <foundation/result.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace appfw {

struct ZipEntryInfo {
  std::string name;
  std::uint64_t uncompressedBytes = 0;
  std::uint64_t compressedBytes = 0;
  bool directory = false;
};

struct ZipItem {
  std::string entryName;  // 使用 '/' 分隔
  std::string filePath;   // 与 data 互斥
  std::string data;
};

// gzip（RFC 1952）。level: -1 默认 / 0..9。失败返回 Error。
APPFW_API Result<std::string> gzipCompress(std::string_view input, int level = -1);
APPFW_API Result<std::string> gzipDecompress(std::string_view input);

// 文件到文件，64KiB 分块流式处理，不整体读入内存；目标写同目录临时文件后原子替换，
// 失败不破坏已存在目标并清理临时文件。
APPFW_API bool gzipCompressFile(const std::string& sourcePath,
                                const std::string& targetPath,
                                Error& error,
                                int level = -1);
APPFW_API bool gzipDecompressFile(const std::string& sourcePath,
                                  const std::string& targetPath,
                                  Error& error);

// zip 归档。entryName 校验：非空、不得绝对路径、不得含 ".." 段、不得含盘符；
// 反斜杠统一转 '/'；filePath 与 data 必须且只能有一个非空。
APPFW_API bool createZip(const std::string& zipPath,
                         const std::vector<ZipItem>& items,
                         Error& error);

// 解压到目标目录（递归创建）。必须防止 zip-slip：任何条目解析后落在目标目录之外即整体失败。
APPFW_API bool extractZip(const std::string& zipPath,
                          const std::string& targetDirectory,
                          Error& error);

APPFW_API bool listZip(const std::string& zipPath,
                       std::vector<ZipEntryInfo>& entries,
                       Error& error);

} // namespace appfw
