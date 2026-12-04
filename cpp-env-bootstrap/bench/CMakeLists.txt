# 基准测试：Google Benchmark，仅 BUILD_BENCHMARK=ON 时构建
# 约定的独立构建目录（见 README §3.3）：
#   cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DBUILD_BENCHMARK=ON
#   cmake --build build-bench --parallel
#   ctest --test-dir build-bench -L benchmark --output-on-failure
include(FetchContent)
FetchContent_Declare(
  benchmark
  URL https://github.com/google/benchmark/archive/refs/tags/v1.8.3.zip
)
set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_INSTALL OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(benchmark)

# 每次 ctest 运行都把 JSON 结果落到 build-bench/bench-results/，供留存与人工对比。
set(APPFW_BENCH_RESULTS_DIR "${CMAKE_BINARY_DIR}/bench-results")
file(MAKE_DIRECTORY "${APPFW_BENCH_RESULTS_DIR}")

# 一个基准一个可执行文件：便于 --benchmark_filter 局部运行与并行构建。
# CTest 用短 min_time（0.05s）控制总时长；人工跑可自行加 --benchmark_repetitions=5。
function(appfw_benchmark name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE
    foundation::foundation project_options project_sanitizers
    benchmark::benchmark)
  add_test(NAME ${name} COMMAND ${name}
    --benchmark_min_time=0.05s
    --benchmark_repetitions=1
    --benchmark_out=${APPFW_BENCH_RESULTS_DIR}/${name}.json
    --benchmark_out_format=json)
  set_tests_properties(${name} PROPERTIES LABELS "benchmark" TIMEOUT 300)
endfunction()

# 零第三方依赖的基准：任何构建配置下都注册。
appfw_benchmark(bench_event_bus)
appfw_benchmark(bench_ttl_cache)
appfw_benchmark(bench_task_queue)
appfw_benchmark(bench_kv_store)   # 内存后端始终可用；SQLite 部分在源码内 #ifdef 门控

# 依赖第三方能力的基准：对应能力关闭时不注册（避免跑桩函数得到无意义的数字）。
if(APPFW_USE_NLOHMANN)
  appfw_benchmark(bench_json_rpc)
  appfw_benchmark(bench_rpc_codec)
endif()

if(APPFW_USE_MBEDTLS)
  appfw_benchmark(bench_crypto)
endif()

if(APPFW_USE_ZLIB)
  appfw_benchmark(bench_compression)
endif()
