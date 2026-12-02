#pragma once

#include <foundation/foundation_api.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace appfw {

// 大文件行索引：open 时分块扫描，仅记录每行的起始字节偏移（不把全文读入内存）。
// getLines(offset,count) 按需 seek 读取可视行，支撑 >100MB 日志的分页/虚拟滚动。
// 内存占用有界：约 lineCount * 8 字节 + 固定读取缓冲。
//
// 行约定：
//   - 空文件 -> 0 行
//   - "a\nb\n" -> 2 行（"a","b"）
//   - "a\nb"   -> 2 行（末行无换行也算一行）
//   - getLines 返回的行已剥去结尾的 '\n' / '\r'
class APPFW_API LineIndex {
public:
  LineIndex();
  ~LineIndex();

  LineIndex(const LineIndex&) = delete;
  LineIndex& operator=(const LineIndex&) = delete;

  // 打开并建立索引；失败返回 false（文件不可读等）。重复调用会先 close。
  bool open(const std::string& path);
  void close();
  bool isOpen() const;

  std::size_t lineCount() const;

  // 读取 [offset, offset+count) 行（0 基），越界自动截断；未打开或 offset 越界返回空。
  std::vector<std::string> getLines(std::size_t offset, std::size_t count) const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace appfw
