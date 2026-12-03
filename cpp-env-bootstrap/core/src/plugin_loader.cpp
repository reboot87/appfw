#include <core/plugin_loader.h>
#include <foundation/plugin.h>
#include <filesystem>
#include <cstring>

#if defined(_WIN32) || defined(__CYGWIN__)
  #include <windows.h>
  static const char* kPluginSuffix = "_plugin.dll";
#else
  #include <dlfcn.h>
  #if defined(__APPLE__)
    static const char* kPluginSuffix = "_plugin.dylib";
  #else
    static const char* kPluginSuffix = "_plugin.so";
  #endif
#endif

namespace appfw {

namespace fs = std::filesystem;

// 全局串行化锁：保护 clearModified → entry() → consumeModified 三步原子。
// 背景：PluginRegistry::last_modified 是共享状态，如果两个 PluginLoader
// 实例的 loadOne 并发执行：
//   Loader A: clearModified() → 空
//   Loader B: clearModified() → 又空了（把 A 的 register 记录清掉）
//   A.entry() → registerFactory("net") → last_modified = ["net"]
//   B.entry() → registerFactory("net") → last_modified = ["net", "net"]
//   A.consumeModified() → ["net", "net"]   ← 包含了 B 的注册
//   B.consumeModified() → []               ← 被 A 清了！
//   → B 析构时不 removeFactories → FreeLibrary(B.dll) → "net" 悬空 factory → SIGSEGV
//
// 解决：全局串行化锁保证三步原子执行。entry 是外部插件代码，可能耗时，
// 但加载阶段本来就是单线程，开销可忽略。
namespace {
std::mutex g_load_serialize;
}

// ========== 平台相关 DLL 加载 ==========

static void* platform_load(const std::string& path, std::string& err_out) {
#if defined(_WIN32) || defined(__CYGWIN__)
  // Windows: LoadLibraryW（宽字符 API，原生支持 Unicode/中文路径）
  //
  // 必须走 fs::path → .wstring() 链，绝对不能自己做编码转换：
  //
  // ❌ std::wstring(path.begin(), path.end())
  //    → 把每个 UTF-8 字节扩成 wchar_t，中文直接乱码
  //
  // ❌ MultiByteToWideChar(CP_UTF8, path.c_str())
  //    → path 来自 fs::path::string()，MinGW 下 string() 返回的是
  //      locale 编码（GBK/CP_ACP）不是 UTF-8。把 GBK 当 UTF-8 转 → 乱码
  //
  // ✅ fs::path(path).wstring()
  //    → directory_iterator 返回的 path 内部已经是原生宽字符
  //      （Win32 FindFirstFileW 的输出）。path.string() 只是为了传给
  //      loadOne/platform_load，在 fs::path 构造时会被当作 locale 编码
  //      读入 → wstring() 再转回原生宽字符。两次对称转换 → 和原始
  //      path 完全一致。MSVC 和 MinGW 行为统一。
  std::wstring wpath = fs::path(path).wstring();

  HMODULE handle = LoadLibraryW(wpath.c_str());
  if (!handle) {
    DWORD err = GetLastError();
    char buf[256] = {};
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                   buf, sizeof(buf), nullptr);
    err_out = buf;
    while (!err_out.empty() && (err_out.back() == '\n' || err_out.back() == '\r'))
      err_out.pop_back();
  }
  return handle;
#else
  // POSIX: dlopen(RTLD_NOW) 立即解析所有符号，加载失败立刻报错
  void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!handle) {
    // dlerror() 在"自上次调用以来无错误"时会返回 nullptr，
    // 直接赋给 std::string 会构造空指针 → UB。这里兜底。
    const char* e = dlerror();
    err_out = e ? e : "dlopen failed (no error message)";
  }
  return handle;
#endif
}

static void platform_unload(void* handle) {
  if (!handle) return;
#if defined(_WIN32) || defined(__CYGWIN__)
  FreeLibrary(static_cast<HMODULE>(handle));
#else
  dlclose(handle);
#endif
}

// ========== PluginLoader ==========

std::string PluginLoader::pluginSuffix() {
  return kPluginSuffix;
}

PluginLoader::PluginLoader(appfw::ILogger& logger) : logger_(logger) {}

PluginLoader::~PluginLoader() {
  // ======== 关键析构顺序 ========
  // 1. 先从 PluginRegistry 里删掉本 loader 加载的插件
  //    → 析构对应的 std::function（lambda 在插件 DLL 内存里）
  // 2. 再 FreeLibrary 卸载所有 DLL（按加载逆序）
  // 如果反过来 → SIGSEGV（已验证）
  std::lock_guard<std::mutex> lock(mutex_);

  for (auto it = my_plugins_.rbegin(); it != my_plugins_.rend(); ++it) {
    PluginRegistry::instance().removeFactories(*it);
  }
  for (auto it = handles_.rbegin(); it != handles_.rend(); ++it) {
    platform_unload(*it);
  }

  handles_.clear();
  paths_.clear();
  my_plugins_.clear();
}

std::vector<LoadResult> PluginLoader::loadFromDirectory(const std::string& directory) {
  std::vector<LoadResult> results;

  std::error_code ec;
  if (!fs::exists(directory, ec)) {
    // 目录不存在不算错误——可能就是个空插件目录，静默返回空
    logger_.info("plugin directory does not exist: " + directory);
    return results;
  }
  if (!fs::is_directory(directory, ec)) {
    LoadResult r;
    r.success = false;
    r.dll_path = directory;
    r.error = "not a directory";
    results.push_back(r);
    return results;
  }

  // 扫目录下所有文件，按后缀匹配插件 DLL
  // 排序后遍历——保证加载顺序稳定（对插件间依赖有意义）
  std::vector<fs::path> candidates;
  for (auto& entry : fs::directory_iterator(directory, ec)) {
    // 用带 error_code 的重载：某个条目不可访问时跳过，而不是抛异常
    // 让整轮插件扫描失败。
    std::error_code entry_ec;
    if (entry.is_regular_file(entry_ec)) {
      candidates.push_back(entry.path());
    }
  }
  std::sort(candidates.begin(), candidates.end());

  for (auto& path : candidates) {
    std::string filename = path.filename().string();
    // 后缀匹配：所有插件 DLL 都统一以 _plugin.dll / .so / .dylib 结尾
    if (filename.size() >= strlen(kPluginSuffix) &&
        filename.compare(filename.size() - strlen(kPluginSuffix),
                          strlen(kPluginSuffix), kPluginSuffix) == 0) {
      results.push_back(loadOne(path.string()));
    }
  }

  return results;
}

LoadResult PluginLoader::loadOne(const std::string& dll_path) {
  LoadResult result;
  result.dll_path = dll_path;
  result.dll_name = fs::path(dll_path).filename().string();

  std::string err;
  void* handle = platform_load(dll_path, err);

  if (!handle) {
    result.success = false;
    result.error = err;
    logger_.error("plugin load failed [" + result.dll_name + "]: " + err);
    return result;
  }

  // ===== 全局串行化：clearModified → entry → consumeModified =====
  // 必须原子执行，否则多个 loader 并发 loadOne 会互相干扰 last_modified。
  // consumeModified 必须无条件执行（哪怕 entry 抛非 std::exception），
  // 否则 my_plugins_ 漏记 → 析构不 removeFactories → FreeLibrary 后悬空
  // factory → SIGSEGV。这里用「块作用域 + 直接在块内 consume」保证。
  std::vector<std::string> registered_names;
  bool entry_failed = false;
  {
    std::lock_guard<std::mutex> serial(g_load_serialize);

    PluginRegistry::instance().clearModified();

    using EntryFn = void(*)();
    EntryFn entry = nullptr;
#if defined(_WIN32) || defined(__CYGWIN__)
    entry = reinterpret_cast<EntryFn>(GetProcAddress(
      static_cast<HMODULE>(handle), "appfw_plugin_entry"));
#else
    entry = reinterpret_cast<EntryFn>(dlsym(handle, "appfw_plugin_entry"));
#endif

    if (!entry) {
      logger_.warn("plugin has no appfw_plugin_entry symbol");
      entry_failed = true;
    } else {
      try {
        entry();
      } catch (const std::exception& e) {
        logger_.error("plugin register exception [" + result.dll_name + "]: " + e.what());
        entry_failed = true;
      } catch (...) {
        logger_.error("plugin register threw non-standard exception [" + result.dll_name + "]");
        entry_failed = true;
      }
    }

    // 在 g_load_serialize 锁内直接 consumeModified — 保证原子
    registered_names = PluginRegistry::instance().consumeModified();
  }

  result.plugin_names = registered_names;

  // 加载失败：entry 不存在 / 抛异常 / 一个都没注册。
  // 必须把「已经注册了一半」的 factory 也删掉，再卸载 DLL：
  //   1) 否则 application 仍会从 names() 里拿到这个"失败"插件并初始化它
  //   2) 若不删就 FreeLibrary → factory lambda 指向已卸载内存 → SIGSEGV
  if (entry_failed || registered_names.empty()) {
    if (!registered_names.empty()) {
      PluginRegistry::instance().removeFactories(registered_names);
    }
    platform_unload(handle);
    result.success = false;
    if (result.error.empty()) {
      result.error = entry_failed ? "plugin entry failed" : "plugin registered nothing";
    }
    logger_.warn("plugin entry failed or registered nothing: " + result.dll_name);
    return result;
  }

  // 加载成功：此时才登记句柄与插件名。句柄登记必须晚于 entry 成功，
  // 保证失败路径不会在 handles_/my_plugins_ 里留下不对齐的空洞。
  result.success = true;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    handles_.push_back(handle);
    paths_.push_back(dll_path);
    my_plugins_.push_back(registered_names);
  }

  logger_.info("plugin loaded: " + result.dll_name
               + " (" + std::to_string(result.plugin_names.size()) + " plugin(s))");
  return result;
}

std::vector<std::string> PluginLoader::loadedPaths() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return paths_;
}

} // namespace appfw
