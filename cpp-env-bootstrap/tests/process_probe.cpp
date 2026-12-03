#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

const char* needValue(int argc, char** argv, int& index, const char* name) {
  if (index + 1 >= argc) {
    std::fprintf(stderr, "missing value for %s\n", name);
    std::exit(2);
  }
  return argv[++index];
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
  _setmode(_fileno(stderr), _O_BINARY);
#endif

  int exitCode = 0;
  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    if (argument == "--exit") {
      exitCode = std::atoi(needValue(argc, argv, i, "--exit"));
    } else if (argument == "--stdout") {
      const char* text = needValue(argc, argv, i, "--stdout");
      std::fwrite(text, 1, std::strlen(text), stdout);
    } else if (argument == "--stderr") {
      const char* text = needValue(argc, argv, i, "--stderr");
      std::fwrite(text, 1, std::strlen(text), stderr);
    } else if (argument == "--stdin-echo") {
      char buffer[4096];
      std::size_t read = 0;
      while ((read = std::fread(buffer, 1, sizeof(buffer), stdin)) > 0) {
        std::fwrite(buffer, 1, read, stdout);
      }
    } else if (argument == "--sleep") {
      const int milliseconds = std::atoi(needValue(argc, argv, i, "--sleep"));
      std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
    } else if (argument == "--pwd") {
      const std::string path = std::filesystem::current_path().string();
      std::fwrite(path.data(), 1, path.size(), stdout);
      std::fputc('\n', stdout);
    } else if (argument == "--env") {
      const char* name = needValue(argc, argv, i, "--env");
      const char* value = std::getenv(name);
      if (value != nullptr) {
        std::fwrite(value, 1, std::strlen(value), stdout);
      }
      std::fputc('\n', stdout);
    } else if (argument == "--big") {
      const long count = std::atol(needValue(argc, argv, i, "--big"));
      std::string chunk(4096, 'x');
      long remaining = count;
      while (remaining > 0) {
        const std::size_t size =
            static_cast<std::size_t>(std::min<long>(remaining, 4096));
        std::fwrite(chunk.data(), 1, size, stdout);
        remaining -= static_cast<long>(size);
      }
    } else {
      std::fprintf(stderr, "unknown argument: %s\n", argument.c_str());
      return 2;
    }
  }

  std::fflush(stdout);
  std::fflush(stderr);
  return exitCode;
}
