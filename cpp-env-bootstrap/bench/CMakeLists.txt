# 基准测试：Google Benchmark，仅 BUILD_BENCHMARK=ON 时构建
include(FetchContent)
FetchContent_Declare(
  benchmark
  URL https://github.com/google/benchmark/archive/refs/tags/v1.8.3.zip
)
set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_INSTALL OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(benchmark)

add_executable(bench_event_bus bench_event_bus.cpp)
target_link_libraries(bench_event_bus PRIVATE
  foundation::foundation project_options project_sanitizers
  benchmark::benchmark)

# 额外 sanitizer 选项：基准跑的时候关掉 ASan/UBSan 会快很多
# 用法示例：
#   cmake -B build-bench -DBUILD_BENCHMARK=ON -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
#   cmake --build build-bench --config Release
#   .\build-bench\bin\bench_event_bus.exe --benchmark_repetitions=5
