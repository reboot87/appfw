#include <foundation/line_index.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace appfw {

struct LineIndex::Impl {
  std::string path;
  std::vector<std::uint64_t> offsets; // 每行起始字节偏移
  std::uint64_t fileSize = 0;
  bool openFlag = false;
};

LineIndex::LineIndex() : impl_(std::make_unique<Impl>()) {}
LineIndex::~LineIndex() = default;

bool LineIndex::open(const std::string& path) {
  close();

  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec) return false;

  std::ifstream in(path, std::ios::binary);
  if (!in) return false;

  impl_->path = path;
  impl_->fileSize = size;
  impl_->offsets.clear();

  if (size == 0) { // 空文件：0 行
    impl_->openFlag = true;
    return true;
  }

  impl_->offsets.push_back(0);

  constexpr std::size_t kBufSize = 1u << 20; // 1MB 分块
  std::vector<char> buf(kBufSize);
  std::uint64_t base = 0;
  while (in) {
    in.read(buf.data(), static_cast<std::streamsize>(kBufSize));
    const std::streamsize got = in.gcount();
    if (got <= 0) break;
    for (std::streamsize i = 0; i < got; ++i) {
      if (buf[static_cast<std::size_t>(i)] == '\n') {
        const std::uint64_t p = base + static_cast<std::uint64_t>(i);
        if (p + 1 < size) impl_->offsets.push_back(p + 1);
      }
    }
    base += static_cast<std::uint64_t>(got);
  }

  impl_->openFlag = true;
  return true;
}

void LineIndex::close() {
  impl_->offsets.clear();
  impl_->offsets.shrink_to_fit();
  impl_->path.clear();
  impl_->fileSize = 0;
  impl_->openFlag = false;
}

bool LineIndex::isOpen() const { return impl_->openFlag; }

std::size_t LineIndex::lineCount() const {
  return impl_->openFlag ? impl_->offsets.size() : 0;
}

std::vector<std::string> LineIndex::getLines(std::size_t offset, std::size_t count) const {
  std::vector<std::string> out;
  if (!impl_->openFlag || offset >= impl_->offsets.size()) return out;

  const std::size_t end = std::min(offset + count, impl_->offsets.size());
  std::ifstream in(impl_->path, std::ios::binary);
  if (!in) return out;

  out.reserve(end - offset);
  for (std::size_t i = offset; i < end; ++i) {
    const std::uint64_t start = impl_->offsets[i];
    const std::uint64_t stop =
        (i + 1 < impl_->offsets.size()) ? impl_->offsets[i + 1] : impl_->fileSize;
    const std::uint64_t len = stop - start;

    std::string line;
    line.resize(static_cast<std::size_t>(len));
    in.seekg(static_cast<std::streamoff>(start));
    in.read(line.data(), static_cast<std::streamsize>(len));
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
      line.pop_back();
    }
    out.push_back(std::move(line));
  }
  return out;
}

} // namespace appfw
