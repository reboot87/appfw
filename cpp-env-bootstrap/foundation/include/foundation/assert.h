#pragma once

#include <cstdio>
#include <cstdlib>

// 断言：Debug 下失败打印条件/位置并 abort；Release（NDEBUG）下编译为空。
// 散布全工程的横切设施，必须早定 API。用法：
//   APPFW_ASSERT(ptr != nullptr);
//   APPFW_ASSERT_MSG(size > 0, "size must be positive");
#ifdef NDEBUG
  #define APPFW_ASSERT(cond) ((void)0)
  #define APPFW_ASSERT_MSG(cond, msg) ((void)0)
#else
  #define APPFW_ASSERT(cond)                                                     \
    do {                                                                         \
      if (!(cond)) {                                                             \
        std::fprintf(stderr, "APPFW_ASSERT failed: %s (%s:%d)\n", #cond,         \
                     __FILE__, __LINE__);                                        \
        std::abort();                                                            \
      }                                                                          \
    } while (0)
  #define APPFW_ASSERT_MSG(cond, msg)                                            \
    do {                                                                         \
      if (!(cond)) {                                                             \
        std::fprintf(stderr, "APPFW_ASSERT failed: %s -- %s (%s:%d)\n", #cond,   \
                     (msg), __FILE__, __LINE__);                                 \
        std::abort();                                                            \
      }                                                                          \
    } while (0)
#endif
