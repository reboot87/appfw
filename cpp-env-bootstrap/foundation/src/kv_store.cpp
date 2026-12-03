#include <foundation/kv_store.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace appfw {

namespace {

class MemoryKvStore final : public IKvStore {
 public:
  bool put(std::string_view key, std::string_view value, Error& /*error*/) override {
    std::lock_guard<std::mutex> lock(mutex_);
    map_[std::string(key)] = std::string(value);
    return true;
  }

  Result<std::string> get(std::string_view key) const override {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = map_.find(std::string(key));
    if (it == map_.end()) return Error{"key not found"};
    return it->second;
  }

  bool contains(std::string_view key, bool& exists, Error& /*error*/) const override {
    std::lock_guard<std::mutex> lock(mutex_);
    exists = map_.find(std::string(key)) != map_.end();
    return true;
  }

  bool remove(std::string_view key, bool& removed, Error& /*error*/) override {
    std::lock_guard<std::mutex> lock(mutex_);
    removed = map_.erase(std::string(key)) > 0;
    return true;
  }

  bool list(std::string_view prefix, std::vector<KvEntry>& entries,
            Error& /*error*/) const override {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> keys;
    keys.reserve(map_.size());
    for (const auto& item : map_) {
      if (item.first.compare(0, prefix.size(), prefix) == 0) {
        keys.push_back(item.first);
      }
    }
    std::sort(keys.begin(), keys.end());
    entries.clear();
    entries.reserve(keys.size());
    for (const auto& key : keys) entries.push_back({key, map_.at(key)});
    return true;
  }

  bool clear(Error& /*error*/) override {
    std::lock_guard<std::mutex> lock(mutex_);
    map_.clear();
    return true;
  }

 private:
  mutable std::mutex mutex_;
  std::unordered_map<std::string, std::string> map_;
};

}  // namespace

std::unique_ptr<IKvStore> createMemoryKvStore() {
  return std::make_unique<MemoryKvStore>();
}

}  // namespace appfw
