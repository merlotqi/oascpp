# Fuzz harnesses. Built only when -DOASCPP_BUILD_FUZZERS=ON: they are not part of
# a normal library build and the sanitizer flags are not something a consumer of
# oascpp::oascpp should inherit.

include(CheckCXXSourceCompiles)

# Probe for a working libFuzzer runtime, not just for the flag. Apple clang
# accepts -fsanitize=fuzzer but does not ship libclang_rt.fuzzer_*, so only the
# link step tells the truth: the probe has no main() and links only if the engine
# provides one.
if(MSVC)
  set(OASCPP_HAVE_LIBFUZZER OFF CACHE INTERNAL "MSVC uses the standalone fuzz driver" FORCE)
else()
  set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer")
  check_cxx_source_compiles("
extern \"C\" int LLVMFuzzerTestOneInput(const unsigned char*, unsigned long);
extern \"C\" int LLVMFuzzerTestOneInput(const unsigned char* data, unsigned long size) {
  return static_cast<int>(data != nullptr) + static_cast<int>(size);
}
" OASCPP_HAVE_LIBFUZZER)
  unset(CMAKE_REQUIRED_FLAGS)
endif()

if(OASCPP_HAVE_LIBFUZZER)
  message(STATUS "oascpp: fuzz targets use libFuzzer")
else()
  message(STATUS "oascpp: no libFuzzer runtime; fuzz targets use the standalone driver")
  set(OASCPP_FUZZ_DRIVER standalone_main.cpp)
  if(NOT OASCPP_ENABLE_SANITIZERS)
    message(STATUS "oascpp: add -DOASCPP_ENABLE_SANITIZERS=ON to instrument the library as well")
  endif()
endif()

# The JSON-backed harnesses need a parser. Reuse an installed package, otherwise
# fetch the same pinned version the conformance runner uses.
find_package(nlohmann_json QUIET)
if(NOT nlohmann_json_FOUND)
  include(FetchContent)
  FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

function(oascpp_add_fuzz_target name)
  set(target "oascpp_${name}")
  add_executable(${target} ${name}.cpp ${OASCPP_FUZZ_DRIVER})
  target_link_libraries(${target} PRIVATE oascpp::oascpp)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(OASCPP_HAVE_LIBFUZZER)
    target_compile_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined)
  endif()
endfunction()

oascpp_add_fuzz_target(fuzz_json_pointer)
oascpp_add_fuzz_target(fuzz_schema)
oascpp_add_fuzz_target(fuzz_openapi)
oascpp_add_fuzz_target(fuzz_regex)

target_link_libraries(oascpp_fuzz_schema PRIVATE nlohmann_json::nlohmann_json)
target_link_libraries(oascpp_fuzz_openapi PRIVATE nlohmann_json::nlohmann_json)
