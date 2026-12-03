#pragma once

#include <foundation/foundation_api.h>
#include <foundation/result.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace appfw {

// 文件变化类型：新增 / 修改 / 删除 / 重命名（Renamed 时 oldPath 有值）。
enum class FileChangeKind { Added, Modified, Removed, Renamed };

struct FileChangeEvent {
  FileChangeKind kind = FileChangeKind::Modified;
  std::string path;     // 变化后的绝对/规范化路径（UTF-8）
  std::string oldPath;  // 仅 Renamed 有值
};

using FileChangeCallback = std::function<void(const FileChangeEvent&)>;

struct FileWatcherOptions {
  bool recursive = false;
  std::uint32_t pollIntervalMs = 200;  // 非 Windows 轮询回退用
};

// 目录监听器：watch 非阻塞启动后台线程，回调在工作线程执行。
class APPFW_API IFileWatcher {
 public:
  virtual ~IFileWatcher() = default;
  // 开始监听目录（非阻塞，后台线程）。同一实例只能监听一个目录；重复 watch 返回 false。
  virtual bool watch(const std::string& directory,
                     FileChangeCallback callback,
                     Error& error) = 0;
  // 停止并等待后台线程退出；幂等。析构自动 stop。
  virtual void stop() = 0;
  virtual bool running() const = 0;
};

APPFW_API std::unique_ptr<IFileWatcher> createFileWatcher(
    const FileWatcherOptions& options = {});

} // namespace appfw
