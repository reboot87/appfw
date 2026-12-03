#include <foundation/process.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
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
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>

extern char** environ;
#endif

namespace appfw {
namespace {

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
    if (!text.empty()) {
      const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                            static_cast<int>(text.size()),
                                            nullptr, 0, nullptr, nullptr);
      if (bytes > 0) {
        message.resize(static_cast<std::size_t>(bytes));
        WideCharToMultiByte(CP_UTF8, 0, text.data(),
                            static_cast<int>(text.size()), message.data(), bytes,
                            nullptr, nullptr);
      }
    }
  }
  if (buffer != nullptr) LocalFree(buffer);
  if (message.empty()) message = "error " + std::to_string(code);
  return message;
}

// 按 Windows 命令行解析规则转义参数（空格、制表符、引号、结尾反斜杠）。
std::wstring quoteArgument(const std::wstring& argument) {
  if (argument.empty()) return L"\"\"";
  const bool needsQuotes =
      argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
  if (!needsQuotes) return argument;

  std::wstring quoted;
  quoted.push_back(L'"');
  for (auto it = argument.begin();;) {
    std::size_t backslashes = 0;
    while (it != argument.end() && *it == L'\\') {
      ++it;
      ++backslashes;
    }
    if (it == argument.end()) {
      quoted.append(backslashes * 2, L'\\');
      break;
    }
    if (*it == L'"') {
      quoted.append(backslashes * 2 + 1, L'\\');
      quoted.push_back(L'"');
    } else {
      quoted.append(backslashes, L'\\');
      quoted.push_back(*it);
    }
    ++it;
  }
  quoted.push_back(L'"');
  return quoted;
}

bool wideEqualsNoCase(const std::wstring& left, const std::wstring& right) {
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    wchar_t a = left[i];
    wchar_t b = right[i];
    if (a >= L'A' && a <= L'Z') a = static_cast<wchar_t>(a - L'A' + L'a');
    if (b >= L'A' && b <= L'Z') b = static_cast<wchar_t>(b - L'A' + L'a');
    if (a != b) return false;
  }
  return true;
}

std::vector<wchar_t> buildEnvironmentBlock(
    bool inherit,
    const std::vector<std::pair<std::string, std::string>>& extra) {
  std::vector<std::wstring> entries;
  if (inherit) {
    LPWCH block = GetEnvironmentStringsW();
    if (block != nullptr) {
      for (LPWCH cursor = block; *cursor != L'\0';) {
        const std::wstring entry(cursor);
        entries.push_back(entry);
        cursor += entry.size() + 1;
      }
      FreeEnvironmentStringsW(block);
    }
  }
  for (const auto& item : extra) {
    const std::wstring name = utf8ToWide(item.first);
    const std::wstring prefix = name + L"=";
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&prefix](const std::wstring& entry) {
                                   if (entry.size() < prefix.size()) return false;
                                   return wideEqualsNoCase(
                                       entry.substr(0, prefix.size()), prefix);
                                 }),
                  entries.end());
    entries.push_back(prefix + utf8ToWide(item.second));
  }

  std::vector<wchar_t> result;
  for (const auto& entry : entries) {
    result.insert(result.end(), entry.begin(), entry.end());
    result.push_back(L'\0');
  }
  result.push_back(L'\0');
  return result;
}

bool createInheritablePipe(HANDLE& readEnd, HANDLE& writeEnd) {
  SECURITY_ATTRIBUTES attributes{};
  attributes.nLength = sizeof(attributes);
  attributes.bInheritHandle = TRUE;
  attributes.lpSecurityDescriptor = nullptr;
  return CreatePipe(&readEnd, &writeEnd, &attributes, 0) != FALSE;
}

struct ReaderContext {
  HANDLE handle = nullptr;
  bool isStderr = false;
  const ProcessOptions* options = nullptr;
  std::string* buffer = nullptr;
  std::atomic<bool>* exceeded = nullptr;
  std::mutex* outputMutex = nullptr;
  std::size_t maxBytes = 0;
};

void readStream(ReaderContext context) {
  char chunk[8192];
  for (;;) {
    DWORD read = 0;
    if (!ReadFile(context.handle, chunk, static_cast<DWORD>(sizeof(chunk)), &read,
                  nullptr) ||
        read == 0) {
      break;
    }
    if (context.options->onOutput) {
      std::lock_guard<std::mutex> outputLock(*context.outputMutex);
      try {
        context.options->onOutput(context.isStderr, chunk,
                                  static_cast<std::size_t>(read));
      } catch (...) {
        // 用户回调异常不得影响进程读取。
      }
    } else {
      if (context.maxBytes > 0 &&
          context.buffer->size() + static_cast<std::size_t>(read) >
              context.maxBytes) {
        context.exceeded->store(true, std::memory_order_relaxed);
        break;
      }
      context.buffer->append(chunk, static_cast<std::size_t>(read));
    }
  }
  CloseHandle(context.handle);
}

#else  // !_WIN32

void closeFd(int& fd) {
  if (fd >= 0) {
    ::close(fd);
    fd = -1;
  }
}

bool writeAll(int fd, const char* data, std::size_t size) {
  std::size_t written = 0;
  while (written < size) {
    const ssize_t n = ::write(fd, data + written, size - written);
    if (n > 0) {
      written += static_cast<std::size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    return false;
  }
  return true;
}

void readAvailable(int& fd, bool isStderr, const ProcessOptions& options,
                   std::string& buffer, std::mutex& outputMutex,
                   bool& exceeded, bool& open) {
  char chunk[8192];
  for (;;) {
    const ssize_t n = ::read(fd, chunk, sizeof(chunk));
    if (n > 0) {
      if (options.onOutput) {
        std::lock_guard<std::mutex> outputLock(outputMutex);
        try {
          options.onOutput(isStderr, chunk, static_cast<std::size_t>(n));
        } catch (...) {
        }
      } else {
        if (options.maxBufferedOutputBytes > 0 &&
            buffer.size() + static_cast<std::size_t>(n) >
                options.maxBufferedOutputBytes) {
          exceeded = true;
          open = false;
          closeFd(fd);
          return;
        }
        buffer.append(chunk, static_cast<std::size_t>(n));
      }
      continue;
    }
    if (n == 0) {
      open = false;
      closeFd(fd);
      return;
    }
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return;
    open = false;
    closeFd(fd);
    return;
  }
}

#endif

}  // namespace

Result<ProcessResult> runProcess(const ProcessOptions& options,
                                 std::uint32_t timeoutMs,
                                 std::string_view stdinData,
                                 CancellationToken cancellationToken) {
  if (options.executable.empty()) {
    return Error{"executable is empty"};
  }

#ifdef _WIN32

  const std::wstring executable = utf8ToWide(options.executable);
  if (executable.empty()) {
    return Error{"executable path is not valid UTF-8"};
  }

  HANDLE stdinRead = nullptr;
  HANDLE stdinWrite = nullptr;
  HANDLE stdoutRead = nullptr;
  HANDLE stdoutWrite = nullptr;
  HANDLE stderrRead = nullptr;
  HANDLE stderrWrite = nullptr;

  const auto closeIfValid = [](HANDLE& handle) {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
      CloseHandle(handle);
      handle = nullptr;
    }
  };

  if (!createInheritablePipe(stdinRead, stdinWrite)) {
    return Error{"failed to create stdin pipe: " +
                 winErrorMessage(GetLastError())};
  }
  if (!createInheritablePipe(stdoutRead, stdoutWrite)) {
    const DWORD code = GetLastError();
    closeIfValid(stdinRead);
    closeIfValid(stdinWrite);
    return Error{"failed to create stdout pipe: " + winErrorMessage(code)};
  }
  if (!createInheritablePipe(stderrRead, stderrWrite)) {
    const DWORD code = GetLastError();
    closeIfValid(stdinRead);
    closeIfValid(stdinWrite);
    closeIfValid(stdoutRead);
    closeIfValid(stdoutWrite);
    return Error{"failed to create stderr pipe: " + winErrorMessage(code)};
  }

  // 父进程持有的端点不得被子进程继承，否则读端永远等不到 EOF。
  if (!SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0) ||
      !SetHandleInformation(stdoutRead, HANDLE_FLAG_INHERIT, 0) ||
      !SetHandleInformation(stderrRead, HANDLE_FLAG_INHERIT, 0)) {
    const DWORD code = GetLastError();
    closeIfValid(stdinRead);
    closeIfValid(stdinWrite);
    closeIfValid(stdoutRead);
    closeIfValid(stdoutWrite);
    closeIfValid(stderrRead);
    closeIfValid(stderrWrite);
    return Error{"failed to configure pipe inheritance: " +
                 winErrorMessage(code)};
  }

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = stdinRead;
  startup.hStdOutput = stdoutWrite;
  startup.hStdError = stderrWrite;

  std::vector<wchar_t> environmentBlock;
  LPVOID environmentPointer = nullptr;
  if (!options.inheritEnvironment || !options.environment.empty()) {
    environmentBlock =
        buildEnvironmentBlock(options.inheritEnvironment, options.environment);
    environmentPointer = environmentBlock.data();
  }

  std::vector<wchar_t> workingDirectory;
  LPCWSTR workingDirectoryPointer = nullptr;
  if (!options.workingDirectory.empty()) {
    const std::wstring wide = utf8ToWide(options.workingDirectory);
    workingDirectory.assign(wide.begin(), wide.end());
    workingDirectory.push_back(L'\0');
    workingDirectoryPointer = workingDirectory.data();
  }

  std::wstring commandLine = quoteArgument(executable);
  for (const auto& argument : options.arguments) {
    commandLine.push_back(L' ');
    commandLine += quoteArgument(utf8ToWide(argument));
  }
  std::vector<wchar_t> commandBuffer(commandLine.begin(), commandLine.end());
  commandBuffer.push_back(L'\0');

  DWORD flags = 0;
  if (options.createNoWindow) flags |= CREATE_NO_WINDOW;
  if (environmentPointer != nullptr) flags |= CREATE_UNICODE_ENVIRONMENT;

  PROCESS_INFORMATION process{};
  if (!CreateProcessW(executable.c_str(), commandBuffer.data(), nullptr, nullptr,
                      TRUE, flags, environmentPointer, workingDirectoryPointer,
                      &startup, &process)) {
    const DWORD code = GetLastError();
    closeIfValid(stdinRead);
    closeIfValid(stdinWrite);
    closeIfValid(stdoutRead);
    closeIfValid(stdoutWrite);
    closeIfValid(stderrRead);
    closeIfValid(stderrWrite);
    return Error{"failed to start process: " + winErrorMessage(code)};
  }

  // 父进程只保留自己需要的端点。
  closeIfValid(stdinRead);
  closeIfValid(stdoutWrite);
  closeIfValid(stderrWrite);

  std::atomic<bool> exceeded{false};
  std::mutex outputMutex;
  std::string standardOutput;
  std::string standardError;

  ReaderContext outContext;
  outContext.handle = stdoutRead;
  outContext.isStderr = false;
  outContext.options = &options;
  outContext.buffer = &standardOutput;
  outContext.exceeded = &exceeded;
  outContext.outputMutex = &outputMutex;
  outContext.maxBytes = options.maxBufferedOutputBytes;

  ReaderContext errContext;
  errContext.handle = stderrRead;
  errContext.isStderr = true;
  errContext.options = &options;
  errContext.buffer = &standardError;
  errContext.exceeded = &exceeded;
  errContext.outputMutex = &outputMutex;
  errContext.maxBytes = options.maxBufferedOutputBytes;

  std::thread stdoutThread(readStream, outContext);
  std::thread stderrThread(readStream, errContext);

  if (!stdinData.empty()) {
    std::size_t written = 0;
    while (written < stdinData.size()) {
      const DWORD chunk = static_cast<DWORD>(
          std::min<std::size_t>(stdinData.size() - written, 64 * 1024));
      DWORD wrote = 0;
      if (!WriteFile(stdinWrite, stdinData.data() + written, chunk, &wrote,
                     nullptr) ||
          wrote == 0) {
        break;
      }
      written += wrote;
    }
  }
  closeIfValid(stdinWrite);

  const auto startedAt = std::chrono::steady_clock::now();
  const bool hasDeadline = timeoutMs > 0;
  bool timedOut = false;
  bool canceled = false;
  bool outputExceeded = false;
  bool waitFailed = false;

  for (;;) {
    const DWORD status = WaitForSingleObject(process.hProcess, 50);
    if (status == WAIT_OBJECT_0) break;
    if (status == WAIT_FAILED) {
      waitFailed = true;
      break;
    }
    if (exceeded.load(std::memory_order_relaxed)) {
      outputExceeded = true;
      break;
    }
    if (cancellationToken.isCanceled()) {
      canceled = true;
      break;
    }
    if (hasDeadline &&
        std::chrono::steady_clock::now() - startedAt >=
            std::chrono::milliseconds(timeoutMs)) {
      timedOut = true;
      break;
    }
  }

  if (exceeded.load(std::memory_order_relaxed)) {
    outputExceeded = true;
  }

  if (timedOut || canceled || outputExceeded || waitFailed) {
    TerminateProcess(process.hProcess, 1);
    WaitForSingleObject(process.hProcess, INFINITE);
  }

  DWORD exitCode = 1;
  GetExitCodeProcess(process.hProcess, &exitCode);

  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);

  stdoutThread.join();
  stderrThread.join();

  if (outputExceeded) {
    return Error{"process output exceeds limit of " +
                 std::to_string(options.maxBufferedOutputBytes) + " bytes"};
  }
  if (timedOut) {
    return Error{"process timeout after " + std::to_string(timeoutMs) + " ms"};
  }
  if (canceled) {
    return Error{"process canceled"};
  }
  if (waitFailed) {
    return Error{"failed to wait for process"};
  }

  ProcessResult result;
  result.exitCode = static_cast<int>(exitCode);
  result.standardOutput = std::move(standardOutput);
  result.standardError = std::move(standardError);
  return result;

#else  // !_WIN32

  std::vector<std::string> argumentStorage;
  argumentStorage.push_back(options.executable);
  for (const auto& argument : options.arguments) {
    argumentStorage.push_back(argument);
  }
  std::vector<char*> arguments;
  arguments.reserve(argumentStorage.size() + 1);
  for (auto& argument : argumentStorage) {
    arguments.push_back(const_cast<char*>(argument.c_str()));
  }
  arguments.push_back(nullptr);

  std::vector<std::string> environmentStorage;
  if (options.inheritEnvironment) {
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
      environmentStorage.push_back(*entry);
    }
  }
  for (const auto& item : options.environment) {
    const std::string prefix = item.first + "=";
    environmentStorage.erase(
        std::remove_if(environmentStorage.begin(), environmentStorage.end(),
                       [&prefix](const std::string& entry) {
                         return entry.size() >= prefix.size() &&
                                entry.compare(0, prefix.size(), prefix) == 0;
                       }),
        environmentStorage.end());
    environmentStorage.push_back(prefix + item.second);
  }
  std::vector<char*> environment;
  environment.reserve(environmentStorage.size() + 1);
  for (auto& entry : environmentStorage) {
    environment.push_back(const_cast<char*>(entry.c_str()));
  }
  environment.push_back(nullptr);

  int stdinPipe[2] = {-1, -1};
  int stdoutPipe[2] = {-1, -1};
  int stderrPipe[2] = {-1, -1};
  if (::pipe(stdinPipe) != 0 || ::pipe(stdoutPipe) != 0 ||
      ::pipe(stderrPipe) != 0) {
    closeFd(stdinPipe[0]);
    closeFd(stdinPipe[1]);
    closeFd(stdoutPipe[0]);
    closeFd(stdoutPipe[1]);
    closeFd(stderrPipe[0]);
    closeFd(stderrPipe[1]);
    return Error{"failed to create pipe: " + std::string(std::strerror(errno))};
  }

  const pid_t pid = ::fork();
  if (pid < 0) {
    closeFd(stdinPipe[0]);
    closeFd(stdinPipe[1]);
    closeFd(stdoutPipe[0]);
    closeFd(stdoutPipe[1]);
    closeFd(stderrPipe[0]);
    closeFd(stderrPipe[1]);
    return Error{"failed to fork: " + std::string(std::strerror(errno))};
  }

  if (pid == 0) {
    ::dup2(stdinPipe[0], STDIN_FILENO);
    ::dup2(stdoutPipe[1], STDOUT_FILENO);
    ::dup2(stderrPipe[1], STDERR_FILENO);
    ::close(stdinPipe[0]);
    ::close(stdinPipe[1]);
    ::close(stdoutPipe[0]);
    ::close(stdoutPipe[1]);
    ::close(stderrPipe[0]);
    ::close(stderrPipe[1]);
    if (!options.workingDirectory.empty() &&
        ::chdir(options.workingDirectory.c_str()) != 0) {
      ::_exit(126);
    }
    ::execve(options.executable.c_str(), arguments.data(), environment.data());
    if (errno == ENOENT && options.executable.find('/') == std::string::npos) {
      ::execvp(options.executable.c_str(), arguments.data());
    }
    ::_exit(127);
  }

  closeFd(stdinPipe[0]);
  closeFd(stdoutPipe[1]);
  closeFd(stderrPipe[1]);

  const int stdinFd = stdinPipe[1];
  const int stdoutFd = stdoutPipe[0];
  const int stderrFd = stderrPipe[0];

  for (const int fd : {stdoutFd, stderrFd}) {
    const int current = ::fcntl(fd, F_GETFL, 0);
    if (current >= 0) ::fcntl(fd, F_SETFL, current | O_NONBLOCK);
  }

  std::mutex outputMutex;
  std::string standardOutput;
  std::string standardError;
  bool stdoutOpen = true;
  bool stderrOpen = true;
  bool exceeded = false;
  bool childRunning = true;
  bool timedOut = false;
  bool canceled = false;
  int status = 0;

  if (!stdinData.empty()) {
    writeAll(stdinFd, stdinData.data(), stdinData.size());
  }
  closeFd(stdinPipe[1]);

  const auto startedAt = std::chrono::steady_clock::now();
  const bool hasDeadline = timeoutMs > 0;

  while (stdoutOpen || stderrOpen || childRunning) {
    struct pollfd descriptors[2];
    int count = 0;
    int stdoutIndex = -1;
    int stderrIndex = -1;
    if (stdoutOpen) {
      descriptors[count].fd = stdoutFd;
      descriptors[count].events = POLLIN;
      descriptors[count].revents = 0;
      stdoutIndex = count++;
    }
    if (stderrOpen) {
      descriptors[count].fd = stderrFd;
      descriptors[count].events = POLLIN;
      descriptors[count].revents = 0;
      stderrIndex = count++;
    }

    const int polled = ::poll(descriptors, static_cast<nfds_t>(count), 100);
    if (polled > 0) {
      if (stdoutIndex >= 0 &&
          (descriptors[stdoutIndex].revents & (POLLIN | POLLHUP | POLLERR))) {
        readAvailable(stdoutPipe[0], false, options, standardOutput, outputMutex,
                      exceeded, stdoutOpen);
      }
      if (stderrIndex >= 0 &&
          (descriptors[stderrIndex].revents & (POLLIN | POLLHUP | POLLERR))) {
        readAvailable(stderrPipe[0], true, options, standardError, outputMutex,
                      exceeded, stderrOpen);
      }
    }

    if (childRunning) {
      const pid_t waited = ::waitpid(pid, &status, WNOHANG);
      if (waited == pid) {
        childRunning = false;
      } else if (waited < 0 && errno != EINTR) {
        childRunning = false;
      }
    }

    if (exceeded) break;
    if (cancellationToken.isCanceled()) {
      canceled = true;
      break;
    }
    if (hasDeadline &&
        std::chrono::steady_clock::now() - startedAt >=
            std::chrono::milliseconds(timeoutMs)) {
      timedOut = true;
      break;
    }
  }

  if (childRunning) {
    ::kill(pid, SIGKILL);
    ::waitpid(pid, &status, 0);
  }

  closeFd(stdoutPipe[0]);
  closeFd(stderrPipe[0]);
  closeFd(stdinPipe[1]);

  if (exceeded) {
    return Error{"process output exceeds limit of " +
                 std::to_string(options.maxBufferedOutputBytes) + " bytes"};
  }
  if (timedOut) {
    return Error{"process timeout after " + std::to_string(timeoutMs) + " ms"};
  }
  if (canceled) {
    return Error{"process canceled"};
  }

  ProcessResult result;
  if (WIFEXITED(status)) {
    result.exitCode = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    result.exitCode = 128 + WTERMSIG(status);
  }
  result.standardOutput = std::move(standardOutput);
  result.standardError = std::move(standardError);
  return result;

#endif
}

}  // namespace appfw
