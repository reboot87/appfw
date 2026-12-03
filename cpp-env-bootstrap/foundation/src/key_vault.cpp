#include <foundation/key_vault.h>

#include <foundation/crypto.h>
#include <foundation/file_utils.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace appfw {
namespace {

void writeU32(std::string& out, std::uint32_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
  out.push_back(static_cast<char>((value >> 16) & 0xFF));
  out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

bool readU32(const std::string& in, std::size_t& offset, std::uint32_t& value) {
  if (offset + 4 > in.size()) return false;
  value = static_cast<std::uint32_t>(static_cast<unsigned char>(in[offset])) |
          (static_cast<std::uint32_t>(static_cast<unsigned char>(in[offset + 1]))
           << 8) |
          (static_cast<std::uint32_t>(static_cast<unsigned char>(in[offset + 2]))
           << 16) |
          (static_cast<std::uint32_t>(static_cast<unsigned char>(in[offset + 3]))
           << 24);
  offset += 4;
  return true;
}

bool readBytes(const std::string& in, std::size_t& offset, std::uint32_t length,
               std::string& out) {
  if (offset + length > in.size()) return false;
  out.assign(in.data() + offset, length);
  offset += length;
  return true;
}

std::string serializeMap(const std::unordered_map<std::string, std::string>& map) {
  std::string out;
  writeU32(out, static_cast<std::uint32_t>(map.size()));
  for (const auto& [key, value] : map) {
    writeU32(out, static_cast<std::uint32_t>(key.size()));
    out.append(key);
    writeU32(out, static_cast<std::uint32_t>(value.size()));
    out.append(value);
  }
  return out;
}

bool parseMap(const std::string& data,
              std::unordered_map<std::string, std::string>& map) {
  std::size_t offset = 0;
  std::uint32_t count = 0;
  if (!readU32(data, offset, count)) return false;
  for (std::uint32_t i = 0; i < count; ++i) {
    std::uint32_t keyLen = 0;
    std::uint32_t valueLen = 0;
    std::string key;
    std::string value;
    if (!readU32(data, offset, keyLen)) return false;
    if (!readBytes(data, offset, keyLen, key)) return false;
    if (!readU32(data, offset, valueLen)) return false;
    if (!readBytes(data, offset, valueLen, value)) return false;
    map[std::move(key)] = std::move(value);
  }
  return offset == data.size();
}

std::string readFileBytes(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  input.seekg(0, std::ios::end);
  const std::streamoff size = input.tellg();
  if (size <= 0) return {};
  input.seekg(0, std::ios::beg);
  std::string content(static_cast<std::size_t>(size), '\0');
  input.read(content.data(), size);
  if (input.gcount() != size) return {};
  return content;
}

class MemoryKeyVault final : public IKeyVault {
public:
  Result<std::string> get(const std::string& key) override {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = map_.find(key);
    if (it == map_.end()) return Error{"key not found: " + key};
    return it->second;
  }
  bool put(const std::string& key, std::string_view value) override {
    std::lock_guard<std::mutex> lock(mutex_);
    map_[key] = std::string(value);
    return true;
  }
  bool remove(const std::string& key) override {
    std::lock_guard<std::mutex> lock(mutex_);
    return map_.erase(key) > 0;
  }
  std::vector<std::string> list() override {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> keys;
    keys.reserve(map_.size());
    for (const auto& [key, _] : map_) keys.push_back(key);
    std::sort(keys.begin(), keys.end());
    return keys;
  }

private:
  std::mutex mutex_;
  std::unordered_map<std::string, std::string> map_;
};

class FileKeyVault final : public IKeyVault {
public:
  FileKeyVault(std::string path, std::string masterKey)
      : path_(std::move(path)), masterKey_(std::move(masterKey)) {
    load();
  }

  Result<std::string> get(const std::string& key) override {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = map_.find(key);
    if (it == map_.end()) return Error{"key not found: " + key};
    return it->second;
  }
  bool put(const std::string& key, std::string_view value) override {
    std::lock_guard<std::mutex> lock(mutex_);
    map_[key] = std::string(value);
    return save();
  }
  bool remove(const std::string& key) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (map_.erase(key) == 0) return false;
    return save();
  }
  std::vector<std::string> list() override {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> keys;
    keys.reserve(map_.size());
    for (const auto& [key, _] : map_) keys.push_back(key);
    std::sort(keys.begin(), keys.end());
    return keys;
  }

private:
  void load() {
    const std::uintmax_t size = fileSize(path_);
    if (size == 0) return;
    const std::string blob = readFileBytes(path_);
    if (blob.empty()) return;
    auto plain = aesGcmDecrypt(masterKey_, blob);
    if (!plain) return;
    parseMap(plain.value(), map_);
  }

  bool save() {
    const std::string plain = serializeMap(map_);
    auto blob = aesGcmEncrypt(masterKey_, plain);
    if (!blob) return false;
    return atomicWrite(path_, blob.value());
  }

  std::mutex mutex_;
  std::string path_;
  std::string masterKey_;
  std::unordered_map<std::string, std::string> map_;
};

} // namespace

std::unique_ptr<IKeyVault> createMemoryKeyVault() {
  return std::make_unique<MemoryKeyVault>();
}

std::unique_ptr<IKeyVault> createFileKeyVault(const std::string& path,
                                              std::string_view masterKey) {
  if (masterKey.size() != kAes256KeySize) return nullptr;
  return std::make_unique<FileKeyVault>(path, std::string(masterKey));
}

} // namespace appfw
