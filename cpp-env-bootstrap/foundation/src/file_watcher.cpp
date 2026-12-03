#include <foundation/file_watcher.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <algorithm>
#endif

namespace appfw {
namespace {

namespace fs = std::filesystem;

#ifdef _WIN32

std::wstring utf8ToWide(const std::string& text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring wide(static_cast<std::size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                      wide.data(), length);
  return wide;
}

std::string wideToUtf8(const std::wstring& text) {
  if (text.empty()) return {};
  const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
  if (length <= 0) return {};
  std::string narrow(static_cast<std::size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                      narrow.data(), length, nullptr, nullptr);
  return narrow;
}

std::string winErrorMessage(DWORD code) {
  wchar_t* buffer = nullptr;
  const DWORD length = FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
      reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
  std::string message;
  if (length > 0 && buffer != nullptr) {
    std::wstring text(buffer, length);
    while (!text.empty() &&
           (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ')) {
      text.pop_back();
    }
    message = wideToUtf8(text);
  }
  if (buffer != nullptr) LocalFree(buffer);
  if (message.empty()) message = "error " + std::to_string(code);
  return message;
}

class WinFileWatcher final : public IFileWatcher {
 public:
  explicit WinFileWatcher(FileWatcherOptions options) : options_(options) {}
  ~WinFileWatcher() override { stop(); }

  WinFileWatcher(const WinFileWatcher&) = delete;
  WinFileWatcher& operator=(const WinFileWatcher&) = delete;

  bool watch(const std::string& directory, FileChangeCallback callback,
             Error& error) override {
    std::lock_guard<std::mutex> lifecycle(lifecycleMutex_);
    if (running_.load()) return false;

    const fs::path input(utf8ToWide(directory));
    std::error_code ec;
    if (!fs::is_directory(input, ec)) {
      error.message = "directory does not exist or is not a directory: " + directory;
      return false;
    }
    const fs::path canonical = fs::weakly_canonical(input, ec);
    root_ = ec ? fs::absolute(input) : canonical;
    callback_ = std::move(callback);
    pendingOldRelative_.clear();

    dirHandle_ = CreateFileW(root_.c_str(), FILE_LIST_DIRECTORY,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
                             nullptr);
    if (dirHandle_ == INVALID_HANDLE_VALUE) {
      error.message = "failed to open directory " + wideToUtf8(root_.wstring()) +
                      ": " + winErrorMessage(GetLastError());
      return false;
    }

    ioEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (ioEvent_ == nullptr || stopEvent_ == nullptr) {
      error.message = "failed to create watcher events: " +
                      winErrorMessage(GetLastError());
      closeHandles();
      return false;
    }
    overlapped_ = OVERLAPPED{};
    overlapped_.hEvent = ioEvent_;

    {
      std::lock_guard<std::mutex> readyLock(readyMutex_);
      ready_ = false;
      startOk_ = false;
      startError_.clear();
    }
    running_.store(true);
    thread_ = std::thread([this] { workerLoop(); });

    {
      std::unique_lock<std::mutex> readyLock(readyMutex_);
      readyCv_.wait(readyLock, [this] { return ready_; });
    }
    if (!startOk_) {
      error.message = startError_.empty() ? "failed to watch directory"
                                          : startError_;
      thread_.join();
      closeHandles();
      running_.store(false);
      return false;
    }
    return true;
  }

  void stop() override {
    std::lock_guard<std::mutex> lifecycle(lifecycleMutex_);
    if (thread_.joinable()) {
      if (stopEvent_ != nullptr) SetEvent(stopEvent_);
      if (dirHandle_ != INVALID_HANDLE_VALUE) CancelIoEx(dirHandle_, &overlapped_);
      thread_.join();
    }
    closeHandles();
    running_.store(false);
  }

  bool running() const override { return running_.load(); }

 private:
  void workerLoop() {
    std::vector<DWORD> buffer(16 * 1024);  // 64 KiB 通知缓冲区
    bool firstAttempt = true;
    for (;;) {
      ResetEvent(ioEvent_);
      DWORD transferred = 0;
      const BOOL issued = ReadDirectoryChangesW(
          dirHandle_, buffer.data(),
          static_cast<DWORD>(buffer.size() * sizeof(DWORD)),
          options_.recursive ? TRUE : FALSE,
          FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
              FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE |
              FILE_NOTIFY_CHANGE_CREATION,
          &transferred, &overlapped_, nullptr);
      if (firstAttempt) {
        {
          std::lock_guard<std::mutex> readyLock(readyMutex_);
          startOk_ = issued != FALSE || GetLastError() == ERROR_IO_PENDING;
          if (!startOk_) {
            startError_ = "ReadDirectoryChangesW failed: " +
                          winErrorMessage(GetLastError());
          }
          ready_ = true;
        }
        readyCv_.notify_all();
        firstAttempt = false;
      }
      if (!issued && GetLastError() != ERROR_IO_PENDING) break;

      HANDLE handles[2] = {ioEvent_, stopEvent_};
      const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
      if (wait == WAIT_OBJECT_0 + 1) {
        CancelPendingIo();
        break;
      }
      if (wait != WAIT_OBJECT_0) break;
      if (WaitForSingleObject(stopEvent_, 0) == WAIT_OBJECT_0) {
        CancelPendingIo();
        break;
      }

      DWORD bytes = 0;
      if (!GetOverlappedResult(dirHandle_, &overlapped_, &bytes, FALSE)) break;
      if (bytes == 0) break;
      processNotifications(reinterpret_cast<const BYTE*>(buffer.data()), bytes);
    }
  }

  void CancelPendingIo() {
    CancelIoEx(dirHandle_, &overlapped_);
    DWORD ignored = 0;
    GetOverlappedResult(dirHandle_, &overlapped_, &ignored, TRUE);
  }

  void processNotifications(const BYTE* data, DWORD size) {
    const BYTE* cursor = data;
    const BYTE* end = data + size;
    for (;;) {
      const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(cursor);
      const std::wstring relative(
          info->FileName,
          static_cast<std::size_t>(info->FileNameLength) / sizeof(WCHAR));
      switch (info->Action) {
        case FILE_ACTION_ADDED:
          emit(FileChangeKind::Added, relative, {});
          break;
        case FILE_ACTION_MODIFIED:
          emit(FileChangeKind::Modified, relative, {});
          break;
        case FILE_ACTION_REMOVED:
          emit(FileChangeKind::Removed, relative, {});
          break;
        case FILE_ACTION_RENAMED_OLD_NAME:
          pendingOldRelative_ = relative;
          break;
        case FILE_ACTION_RENAMED_NEW_NAME:
          emit(FileChangeKind::Renamed, relative, pendingOldRelative_);
          pendingOldRelative_.clear();
          break;
        default:
          break;
      }
      if (info->NextEntryOffset == 0) break;
      cursor += info->NextEntryOffset;
      if (cursor >= end) break;
    }
  }

  void emit(FileChangeKind kind, const std::wstring& relative,
            const std::wstring& oldRelative) {
    FileChangeEvent event;
    event.kind = kind;
    event.path = wideToUtf8((root_ / fs::path(relative)).wstring());
    if (!oldRelative.empty()) {
      event.oldPath = wideToUtf8((root_ / fs::path(oldRelative)).wstring());
    }
    if (!callback_) return;
    try {
      callback_(event);
    } catch (...) {
      // 用户回调异常不得终止监听线程。
    }
  }

  void closeHandles() {
    if (dirHandle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(dirHandle_);
      dirHandle_ = INVALID_HANDLE_VALUE;
    }
    if (ioEvent_ != nullptr) {
      CloseHandle(ioEvent_);
      ioEvent_ = nullptr;
    }
    if (stopEvent_ != nullptr) {
      CloseHandle(stopEvent_);
      stopEvent_ = nullptr;
    }
  }

  FileWatcherOptions options_;
  std::mutex lifecycleMutex_;
  std::thread thread_;
  std::atomic<bool> running_{false};

  std::mutex readyMutex_;
  std::condition_variable readyCv_;
  bool ready_ = false;
  bool startOk_ = false;
  std::string startError_;

  fs::path root_;
  FileChangeCallback callback_;
  HANDLE dirHandle_ = INVALID_HANDLE_VALUE;
  HANDLE ioEvent_ = nullptr;
  HANDLE stopEvent_ = nullptr;
  OVERLAPPED overlapped_{};
  std::wstring pendingOldRelative_;
};

#else  // !_WIN32

class PollFileWatcher final : public IFileWatcher {
 public:
  explicit PollFileWatcher(FileWatcherOptions options) : options_(options) {}
  ~PollFileWatcher() override { stop(); }

  PollFileWatcher(const PollFileWatcher&) = delete;
  PollFileWatcher& operator=(const PollFileWatcher&) = delete;

  bool watch(const std::string& directory, FileChangeCallback callback,
             Error& error) override {
    std::lock_guard<std::mutex> lifecycle(lifecycleMutex_);
    if (running_.load()) return false;

    const fs::path input = fs::u8path(directory);
    std::error_code ec;
    if (!fs::is_directory(input, ec)) {
      error.message = "directory does not exist or is not a directory: " + directory;
      return false;
    }
    const fs::path canonical = fs::weakly_canonical(input, ec);
    root_ = ec ? fs::absolute(input) : canonical;
    callback_ = std::move(callback);

    {
      std::lock_guard<std::mutex> waitLock(waitMutex_);
      stopRequested_ = false;
    }
    {
      std::lock_guard<std::mutex> readyLock(readyMutex_);
      ready_ = false;
    }
    running_.store(true);
    thread_ = std::thread([this] { workerLoop(); });

    std::unique_lock<std::mutex> readyLock(readyMutex_);
    readyCv_.wait(readyLock, [this] { return ready_; });
    return true;
  }

  void stop() override {
    std::lock_guard<std::mutex> lifecycle(lifecycleMutex_);
    if (thread_.joinable()) {
      {
        std::lock_guard<std::mutex> waitLock(waitMutex_);
        stopRequested_ = true;
      }
      waitCv_.notify_all();
      thread_.join();
    }
    running_.store(false);
  }

  bool running() const override { return running_.load(); }

 private:
  using FileInfo = std::pair<std::uintmax_t, fs::file_time_type>;
  using Snapshot = std::map<std::string, FileInfo>;

  static std::string normalize(const fs::path& path) {
    std::error_code ec;
    const fs::path canonical = fs::weakly_canonical(path, ec);
    return (ec ? path : canonical).u8string();
  }

  static void addEntry(Snapshot& snapshot, const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || ec) return;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec) return;
    const fs::file_time_type mtime = fs::last_write_time(path, ec);
    if (ec) return;
    snapshot.emplace(normalize(path), FileInfo{size, mtime});
  }

  Snapshot takeSnapshot() const {
    Snapshot snapshot;
    std::error_code ec;
    const auto flags = fs::directory_options::skip_permission_denied;
    if (options_.recursive) {
      for (fs::recursive_directory_iterator it(root_, flags, ec), end;
           !ec && it != end; it.increment(ec)) {
        addEntry(snapshot, it->path());
      }
    } else {
      for (fs::directory_iterator it(root_, flags, ec), end; !ec && it != end;
           it.increment(ec)) {
        addEntry(snapshot, it->path());
      }
    }
    return snapshot;
  }

  void workerLoop() {
    Snapshot previous = takeSnapshot();
    {
      std::lock_guard<std::mutex> readyLock(readyMutex_);
      ready_ = true;
    }
    readyCv_.notify_all();

    const auto interval =
        std::chrono::milliseconds(std::max<std::uint32_t>(options_.pollIntervalMs, 10));
    for (;;) {
      {
        std::unique_lock<std::mutex> waitLock(waitMutex_);
        if (waitCv_.wait_for(waitLock, interval,
                             [this] { return stopRequested_; })) {
          break;
        }
      }
      Snapshot current = takeSnapshot();
      for (const auto& entry : current) {
        const auto old = previous.find(entry.first);
        if (old == previous.end()) {
          emit(FileChangeKind::Added, entry.first, {});
        } else if (old->second != entry.second) {
          emit(FileChangeKind::Modified, entry.first, {});
        }
      }
      for (const auto& entry : previous) {
        if (current.find(entry.first) == current.end()) {
          emit(FileChangeKind::Removed, entry.first, {});
        }
      }
      previous = std::move(current);
    }
  }

  void emit(FileChangeKind kind, const std::string& path,
            const std::string& oldPath) {
    FileChangeEvent event;
    event.kind = kind;
    event.path = path;
    event.oldPath = oldPath;
    if (!callback_) return;
    try {
      callback_(event);
    } catch (...) {
      // 用户回调异常不得终止监听线程。
    }
  }

  FileWatcherOptions options_;
  std::mutex lifecycleMutex_;
  std::thread thread_;
  std::atomic<bool> running_{false};

  std::mutex readyMutex_;
  std::condition_variable readyCv_;
  bool ready_ = false;

  std::mutex waitMutex_;
  std::condition_variable waitCv_;
  bool stopRequested_ = false;

  fs::path root_;
  FileChangeCallback callback_;
};

#endif

}  // namespace

std::unique_ptr<IFileWatcher> createFileWatcher(
    const FileWatcherOptions& options) {
#ifdef _WIN32
  return std::make_unique<WinFileWatcher>(options);
#else
  return std::make_unique<PollFileWatcher>(options);
#endif
}

}  // namespace appfw
