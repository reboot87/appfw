#include <foundation/file_watcher.h>
#include <foundation/id.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

void writeFile(const fs::path& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  out.flush();
}

std::string canonicalString(const fs::path& path) {
  std::error_code ec;
  const fs::path canonical = fs::weakly_canonical(path, ec);
  return (ec ? path : canonical).u8string();
}

std::string canonicalString(const std::string& path) {
  return canonicalString(fs::u8path(path));
}

class TempDirectory {
 public:
  TempDirectory()
      : path_(fs::temp_directory_path() / ("appfw_watch_" + appfw::newUuid())) {
    std::error_code ec;
    fs::create_directories(path_, ec);
  }
  ~TempDirectory() {
    std::error_code ec;
    fs::remove_all(path_, ec);
  }

  const fs::path& path() const { return path_; }

 private:
  fs::path path_;
};

class Collector {
 public:
  appfw::FileChangeCallback callback() {
    return [this](const appfw::FileChangeEvent& event) {
      std::lock_guard<std::mutex> lock(mutex_);
      events_.push_back(event);
      condition_.notify_all();
    };
  }

  bool waitFor(
      const std::function<bool(const std::vector<appfw::FileChangeEvent>&)>&
          predicate,
      std::chrono::milliseconds timeout = 5s) {
    std::unique_lock<std::mutex> lock(mutex_);
    return condition_.wait_for(lock, timeout,
                               [&] { return predicate(events_); });
  }

  std::vector<appfw::FileChangeEvent> snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_;
  }

 private:
  std::mutex mutex_;
  std::condition_variable condition_;
  std::vector<appfw::FileChangeEvent> events_;
};

bool isAddedOrModified(const appfw::FileChangeEvent& event) {
  return event.kind == appfw::FileChangeKind::Added ||
         event.kind == appfw::FileChangeKind::Modified;
}

}  // namespace

TEST(FileWatcher, DetectsCreatedFile) {
  TempDirectory directory;
  Collector collector;
  appfw::Error error;
  auto watcher = appfw::createFileWatcher();
  ASSERT_TRUE(watcher->watch(directory.path().u8string(), collector.callback(),
                             error))
      << error.message;

  const fs::path file = directory.path() / "created.txt";
  writeFile(file, "hello");
  const std::string expected = canonicalString(file);

  EXPECT_TRUE(collector.waitFor(
      [&](const std::vector<appfw::FileChangeEvent>& events) {
        for (const auto& event : events) {
          if (canonicalString(event.path) == expected &&
              isAddedOrModified(event)) {
            return true;
          }
        }
        return false;
      }));
  watcher->stop();
  EXPECT_FALSE(watcher->running());
}

TEST(FileWatcher, DetectsModifiedFile) {
  TempDirectory directory;
  const fs::path file = directory.path() / "modified.txt";
  writeFile(file, "before");

  Collector collector;
  appfw::Error error;
  auto watcher = appfw::createFileWatcher();
  ASSERT_TRUE(watcher->watch(directory.path().u8string(), collector.callback(),
                             error))
      << error.message;

  writeFile(file, "after with more content");
  const std::string expected = canonicalString(file);

  EXPECT_TRUE(collector.waitFor(
      [&](const std::vector<appfw::FileChangeEvent>& events) {
        for (const auto& event : events) {
          if (canonicalString(event.path) == expected &&
              isAddedOrModified(event)) {
            return true;
          }
        }
        return false;
      }));
}

TEST(FileWatcher, DetectsRemovedFile) {
  TempDirectory directory;
  const fs::path file = directory.path() / "removed.txt";
  writeFile(file, "bye");

  Collector collector;
  appfw::Error error;
  auto watcher = appfw::createFileWatcher();
  ASSERT_TRUE(watcher->watch(directory.path().u8string(), collector.callback(),
                             error))
      << error.message;

  std::error_code ec;
  fs::remove(file, ec);
  ASSERT_FALSE(ec);
  const std::string expected = canonicalString(file);

  EXPECT_TRUE(collector.waitFor(
      [&](const std::vector<appfw::FileChangeEvent>& events) {
        for (const auto& event : events) {
          if (event.kind == appfw::FileChangeKind::Removed &&
              canonicalString(event.path) == expected) {
            return true;
          }
        }
        return false;
      }));
}

TEST(FileWatcher, DetectsRename) {
  TempDirectory directory;
  const fs::path oldFile = directory.path() / "old.txt";
  const fs::path newFile = directory.path() / "new.txt";
  writeFile(oldFile, "content");

  Collector collector;
  appfw::Error error;
  auto watcher = appfw::createFileWatcher();
  ASSERT_TRUE(watcher->watch(directory.path().u8string(), collector.callback(),
                             error))
      << error.message;

  std::error_code ec;
  fs::rename(oldFile, newFile, ec);
  ASSERT_FALSE(ec);

  const std::string expectedOld = canonicalString(oldFile);
  const std::string expectedNew = canonicalString(newFile);

#ifdef _WIN32
  EXPECT_TRUE(collector.waitFor(
      [&](const std::vector<appfw::FileChangeEvent>& events) {
        for (const auto& event : events) {
          if (event.kind == appfw::FileChangeKind::Renamed &&
              canonicalString(event.path) == expectedNew &&
              canonicalString(event.oldPath) == expectedOld) {
            return true;
          }
        }
        return false;
      }));
#else
  EXPECT_TRUE(collector.waitFor(
      [&](const std::vector<appfw::FileChangeEvent>& events) {
        for (const auto& event : events) {
          if (canonicalString(event.path) == expectedNew ||
              canonicalString(event.oldPath) == expectedOld) {
            return true;
          }
        }
        return false;
      }));
#endif
}

TEST(FileWatcher, RejectsMissingDirectory) {
  const fs::path missing =
      fs::temp_directory_path() / ("appfw_missing_" + appfw::newUuid());
  Collector collector;
  appfw::Error error;
  auto watcher = appfw::createFileWatcher();

  EXPECT_FALSE(watcher->watch(missing.u8string(), collector.callback(), error));
  EXPECT_FALSE(error.message.empty());
  EXPECT_FALSE(watcher->running());
}

TEST(FileWatcher, StopIsIdempotent) {
  TempDirectory directory;
  Collector collector;
  appfw::Error error;
  auto watcher = appfw::createFileWatcher();
  ASSERT_TRUE(watcher->watch(directory.path().u8string(), collector.callback(),
                             error))
      << error.message;
  EXPECT_TRUE(watcher->running());

  watcher->stop();
  EXPECT_FALSE(watcher->running());
  watcher->stop();
  EXPECT_FALSE(watcher->running());
}

TEST(FileWatcher, DetectsFileInSubdirectoryWhenRecursive) {
  TempDirectory directory;
  const fs::path subdirectory = directory.path() / "nested";
  std::error_code ec;
  fs::create_directories(subdirectory, ec);
  ASSERT_FALSE(ec);

  appfw::FileWatcherOptions options;
  options.recursive = true;
  Collector collector;
  appfw::Error error;
  auto watcher = appfw::createFileWatcher(options);
  ASSERT_TRUE(watcher->watch(directory.path().u8string(), collector.callback(),
                             error))
      << error.message;

  const fs::path file = subdirectory / "deep.txt";
  writeFile(file, "deep");
  const std::string expected = canonicalString(file);

  EXPECT_TRUE(collector.waitFor(
      [&](const std::vector<appfw::FileChangeEvent>& events) {
        for (const auto& event : events) {
          if (canonicalString(event.path) == expected &&
              isAddedOrModified(event)) {
            return true;
          }
        }
        return false;
      }));
}

TEST(FileWatcher, CallbackExceptionDoesNotStopWatcher) {
  TempDirectory directory;
  std::atomic<int> calls{0};
  int delivered = 0;
  std::mutex mutex;
  std::condition_variable condition;

  appfw::Error error;
  auto watcher = appfw::createFileWatcher();
  ASSERT_TRUE(watcher->watch(
      directory.path().u8string(),
      [&](const appfw::FileChangeEvent&) {
        const int call = ++calls;
        if (call == 1) {
          throw std::runtime_error("callback boom");
        }
        {
          std::lock_guard<std::mutex> lock(mutex);
          ++delivered;
        }
        condition.notify_all();
      },
      error))
      << error.message;

  writeFile(directory.path() / "first.txt", "one");
  writeFile(directory.path() / "second.txt", "two");

  {
    std::unique_lock<std::mutex> lock(mutex);
    EXPECT_TRUE(condition.wait_for(lock, 5s, [&] { return delivered >= 1; }));
  }
  EXPECT_GE(calls.load(), 2);
  EXPECT_TRUE(watcher->running());
}
