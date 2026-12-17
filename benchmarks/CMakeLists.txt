find_package(benchmark QUIET)
if(NOT benchmark_FOUND)
  include(FetchContent)
  set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)

  FetchContent_Declare(
    benchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG v1.9.1
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(benchmark)
endif()
add_executable(oascpp_benchmarks bench_validate_decode.cpp bench_schema_regex.cpp bench_concurrent.cpp)
target_link_libraries(oascpp_benchmarks PRIVATE oascpp::oascpp benchmark::benchmark_main)
if(MSVC)
  target_compile_options(oascpp_benchmarks PRIVATE /W4)
else()
  target_compile_options(oascpp_benchmarks PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(oascpp_regex_benchmarks bench_regex.cpp)
target_link_libraries(oascpp_regex_benchmarks PRIVATE oascpp::oascpp benchmark::benchmark_main)
if(MSVC)
  target_compile_options(oascpp_regex_benchmarks PRIVATE /W4)
else()
  target_compile_options(oascpp_regex_benchmarks PRIVATE -Wall -Wextra -Wpedantic)
endif()
