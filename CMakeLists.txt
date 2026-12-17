cmake_minimum_required(VERSION 3.16)

project(oascpp
  VERSION 0.9.0
  DESCRIPTION "JSON Schema validation core for OpenAPI-oriented C++ projects"
  LANGUAGES CXX)

include(GNUInstallDirs)

add_library(oascpp STATIC
  src/binding/error.cpp
  src/core/document_builder.cpp
  src/core/error.cpp
  src/core/json_pointer.cpp
  src/core/value.cpp
  src/detail/json_pointer_nav.cpp
  src/detail/uri.cpp
  src/regex/compiled_table.cpp
  src/regex/compiler.cpp
  src/regex/matcher.cpp
  src/schema/compiler.cpp
  src/schema/error.cpp
  src/schema/inspect.cpp
  src/schema/detail/compiler_dialect.cpp
  src/schema/detail/compiler_keyword_core.cpp
  src/schema/detail/compiler_keyword_object_composition.cpp
  src/schema/detail/compiler_keyword_string_array.cpp
  src/schema/detail/compiler_references.cpp
  src/schema/detail/compiler_resources.cpp
  src/schema/detail/compiler_storage.cpp
  src/schema/validator.cpp
  src/schema/detail/validator_composition.cpp
  src/schema/detail/validator_helpers.cpp
  src/schema/detail/validator_number_string_array.cpp
  src/schema/detail/validator_object.cpp
  src/schema/detail/validator_output.cpp
  src/schema/detail/validator_unevaluated.cpp
  src/schema/registry.cpp
  src/schema/schema.cpp
  src/openapi/compiler.cpp
  src/openapi/detail/compiler_objects.cpp
  src/openapi/detail/compiler_references.cpp
  src/openapi/document.cpp
  src/openapi/error.cpp
)

add_library(oascpp::oascpp ALIAS oascpp)

target_compile_features(oascpp PUBLIC cxx_std_17)
if(MSVC)
  # Library sources contain UTF-8 comments; keep the source charset explicit so
  # MSVC never warns about non-ASCII characters on non-UTF-8 locales.
  target_compile_options(oascpp PRIVATE /utf-8)
endif()
target_include_directories(oascpp PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

option(OASCPP_ENABLE_WARNINGS "Enable strict compiler warnings" ON)
if(OASCPP_ENABLE_WARNINGS)
  if(MSVC)
    target_compile_options(oascpp PRIVATE /W4)
  else()
    target_compile_options(oascpp PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()

option(OASCPP_ENABLE_SANITIZERS "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(OASCPP_ENABLE_SANITIZERS)
  if(MSVC)
    target_compile_options(oascpp PUBLIC /fsanitize=address)
    target_link_options(oascpp PUBLIC /fsanitize=address)
  else()
    target_compile_options(oascpp PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(oascpp PUBLIC -fsanitize=address,undefined)
  endif()
endif()

option(OASCPP_BUILD_TESTS "Build the oascpp test suite" ON)
option(OASCPP_BUILD_EXAMPLES "Build the example programs" ON)
option(OASCPP_REQUIRE_OPTIONAL_DEPS "Require optional dependencies for tests, examples, and fuzzers; fetch pinned versions when unavailable" OFF)
option(OASCPP_BUILD_CONFORMANCE_TESTS "Build the official JSON Schema 2020-12 conformance test runner" OFF)
option(OASCPP_BUILD_BENCHMARKS "Build oascpp micro-benchmarks" OFF)
option(OASCPP_BUILD_FUZZERS "Build the libFuzzer harnesses" OFF)

set(OASCPP_CONFORMANCE_SUITE_DIR "" CACHE PATH "Optional local path to JSON-Schema-Test-Suite")

if(OASCPP_BUILD_TESTS OR OASCPP_BUILD_EXAMPLES OR OASCPP_BUILD_FUZZERS)
  include(cmake/oascpp-optional-dependencies.cmake)
  oascpp_resolve_optional_dependencies()
endif()

if(OASCPP_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(OASCPP_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(OASCPP_BUILD_BENCHMARKS)
  add_subdirectory(benchmarks)
endif()

if(OASCPP_BUILD_FUZZERS)
  add_subdirectory(fuzz)
endif()

include(CMakePackageConfigHelpers)

install(TARGETS oascpp EXPORT oascppTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(EXPORT oascppTargets
  FILE oascppTargets.cmake
  NAMESPACE oascpp::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/oascpp)

configure_package_config_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/cmake/oascpp-config.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/oascpp-config.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/oascpp)

write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/oascpp-config-version.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion)

install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/oascpp-config.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/oascpp-config-version.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/oascpp)
