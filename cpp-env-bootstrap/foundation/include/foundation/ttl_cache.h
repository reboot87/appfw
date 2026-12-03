#pragma once

// 线程安全 TTL-LRU 缓存：纯标准库泛型模板，零第三方依赖，任何构建配置下可用。
// - capacity：最大条目数，插入超容量时淘汰最久未访问（LRU）。
// - ttl：条目存活时长，get/contains 时惰性判过期；过期条目被视为不存在并清除。
// 不启动后台清理线程——惰性淘汰足够且无额外线程复杂度。

#include <chrono>
#include <cstddef>
#include <list>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>

namespace appfw {

template <typename K, typename V>
class TtlLruCache {
 public:
  using Clock = std::chrono::steady_clock;
  using TimePoint = Clock::time_point;

  TtlLruCache(std::size_t capacity, std::chrono::milliseconds ttl)
      : capacity_(capacity), ttl_(ttl) {}

  // 写入（使用缓存默认 ttl）。已存在则更新值并刷新为最近使用。
  void put(const K& key, const V& value) { put(key, value, ttl_); }

  // 写入并单独指定该条目的 ttl。
  void put(const K& key, const V& value, std::chrono::milliseconds ttl) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (capacity_ == 0) return;
    const TimePoint expires = Clock::now() + ttl;
    auto it = map_.find(key);
    if (it != map_.end()) {
      it->second.first.value = value;
      it->second.first.expires = expires;
      order_.splice(order_.begin(), order_, it->second.second);
      return;
    }
    order_.push_front(key);
    map_.emplace(key, EntryPos{Entry{value, expires}, order_.begin()});
    while (map_.size() > capacity_) {
      const K& victim = order_.back();
      map_.erase(victim);
      order_.pop_back();
    }
  }

  // 命中且未过期返回值的拷贝（并提升为最近使用）；未命中或过期返回 std::nullopt。
  std::optional<V> get(const K& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = map_.find(key);
    if (it == map_.end()) return std::nullopt;
    if (Clock::now() >= it->second.first.expires) {
      order_.erase(it->second.second);
      map_.erase(it);
      return std::nullopt;
    }
    order_.splice(order_.begin(), order_, it->second.second);
    return it->second.first.value;
  }

  // 是否存在且未过期（不改变访问顺序）。
  bool contains(const K& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = map_.find(key);
    if (it == map_.end()) return false;
    if (Clock::now() >= it->second.first.expires) {
      order_.erase(it->second.second);
      map_.erase(it);
      return false;
    }
    return true;
  }

  // 移除指定 key；返回是否确实移除了一个条目。
  bool remove(const K& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = map_.find(key);
    if (it == map_.end()) return false;
    order_.erase(it->second.second);
    map_.erase(it);
    return true;
  }

  void clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    order_.clear();
    map_.clear();
  }

  // 当前条目数（含尚未被惰性清除的过期项）。
  std::size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return map_.size();
  }

 private:
  struct Entry {
    V value;
    TimePoint expires;
  };
  using OrderIter = typename std::list<K>::iterator;
  struct EntryPos {
    Entry first;
    OrderIter second;
  };

  std::size_t capacity_;
  std::chrono::milliseconds ttl_;
  mutable std::mutex mutex_;
  std::list<K> order_;  // front = 最近使用
  std::unordered_map<K, EntryPos> map_;
};

}  // namespace appfw
