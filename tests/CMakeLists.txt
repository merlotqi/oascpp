include(FetchContent)

set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
if(MSVC)
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
endif()

FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.16.0
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(googletest)

# Optional adapters. OASCPP_REQUIRE_ADAPTERS turns these into required test
# dependencies and fetches pinned versions when the packages are not installed.
find_package(nlohmann_json QUIET)
find_package(yaml-cpp QUIET)

if(OASCPP_REQUIRE_ADAPTERS AND NOT nlohmann_json_FOUND)
  FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

if(OASCPP_REQUIRE_ADAPTERS AND NOT yaml-cpp_FOUND)
  set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
  set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    yaml-cpp
    GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
    GIT_TAG yaml-cpp-0.9.0
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(yaml-cpp)
endif()

set(OASCPP_NLOHMANN_JSON_TARGET "")
if(TARGET nlohmann_json::nlohmann_json)
  set(OASCPP_NLOHMANN_JSON_TARGET nlohmann_json::nlohmann_json)
endif()

set(OASCPP_YAML_CPP_TARGET "")
if(TARGET yaml-cpp::yaml-cpp)
  set(OASCPP_YAML_CPP_TARGET yaml-cpp::yaml-cpp)
elseif(TARGET yaml-cpp)
  set(OASCPP_YAML_CPP_TARGET yaml-cpp)
endif()

if(OASCPP_REQUIRE_ADAPTERS AND (NOT OASCPP_NLOHMANN_JSON_TARGET OR NOT OASCPP_YAML_CPP_TARGET))
  message(FATAL_ERROR
    "OASCPP_REQUIRE_ADAPTERS is ON, but nlohmann/json or yaml-cpp could not be configured")
endif()

# One executable and one CTest entry per test source. Adding a case only needs a
# new oascpp_add_unit_test() line below; nothing else in this file changes.
# Target names keep the oascpp_tests_ prefix so `ctest -R oascpp_tests` still
# selects the whole unit-test suite.
function(oascpp_add_unit_test target)
  add_executable(${target} ${ARGN})
  target_link_libraries(${target} PRIVATE oascpp::oascpp GTest::gtest_main)

  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  if(OASCPP_ENABLE_SANITIZERS)
    target_compile_definitions(${target} PRIVATE OASCPP_TESTS_SANITIZERS_ENABLED=1)
  endif()

  if(OASCPP_NLOHMANN_JSON_TARGET)
    target_link_libraries(${target} PRIVATE ${OASCPP_NLOHMANN_JSON_TARGET})
  endif()
  if(OASCPP_YAML_CPP_TARGET)
    target_link_libraries(${target} PRIVATE ${OASCPP_YAML_CPP_TARGET})
  endif()

  add_test(NAME ${target} COMMAND ${target})
  set(OASCPP_UNIT_TEST_TARGETS ${OASCPP_UNIT_TEST_TARGETS} ${target} PARENT_SCOPE)
endfunction()

set(OASCPP_UNIT_TEST_TARGETS)

oascpp_add_unit_test(oascpp_tests_binding test_binding.cpp binding_fixture.cpp)
oascpp_add_unit_test(oascpp_tests_static_binding test_static_binding.cpp)
oascpp_add_unit_test(oascpp_tests_value test_value.cpp)
oascpp_add_unit_test(oascpp_tests_json_pointer test_json_pointer.cpp)
oascpp_add_unit_test(oascpp_tests_error test_error.cpp)
oascpp_add_unit_test(oascpp_tests_formats_regex test_formats_regex.cpp)
oascpp_add_unit_test(oascpp_tests_regex_engine test_regex_engine.cpp)
oascpp_add_unit_test(oascpp_tests_std_regex test_std_regex.cpp)
oascpp_add_unit_test(oascpp_tests_ecma_262_regex_schema test_ecma_262_regex_schema.cpp)
oascpp_add_unit_test(oascpp_tests_result test_result.cpp)
oascpp_add_unit_test(oascpp_tests_nlohmann_json test_nlohmann_json.cpp)
oascpp_add_unit_test(oascpp_tests_yaml_cpp test_yaml_cpp.cpp)
oascpp_add_unit_test(oascpp_tests_schema test_schema.cpp)
oascpp_add_unit_test(oascpp_tests_schema_2020_12 test_schema_2020_12.cpp)
oascpp_add_unit_test(oascpp_tests_schema_session test_schema_session.cpp)
oascpp_add_unit_test(oascpp_tests_schema_resources test_schema_resources.cpp)
oascpp_add_unit_test(oascpp_tests_schema_inspect test_schema_inspect.cpp)
oascpp_add_unit_test(oascpp_tests_schema_extensions test_schema_extensions.cpp)
oascpp_add_unit_test(oascpp_tests_schema_openapi30 test_schema_openapi30.cpp)
oascpp_add_unit_test(oascpp_tests_uri test_uri.cpp)
oascpp_add_unit_test(oascpp_tests_openapi_document test_openapi_document.cpp)
oascpp_add_unit_test(oascpp_tests_openapi_3_2 test_openapi_3_2.cpp)

# Aggregate build target: `cmake --build build --target oascpp_tests` keeps
# working, and `ctest -R oascpp_tests` selects every unit test executable.
add_custom_target(oascpp_tests DEPENDS ${OASCPP_UNIT_TEST_TARGETS})

if(OASCPP_BUILD_CONFORMANCE_TESTS)
  find_package(nlohmann_json QUIET)
  if(NOT nlohmann_json_FOUND)
    FetchContent_Declare(
      nlohmann_json
      GIT_REPOSITORY https://github.com/nlohmann/json.git
      GIT_TAG v3.11.3
      GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(nlohmann_json)
  endif()

  if(OASCPP_CONFORMANCE_SUITE_DIR)
    set(OASCPP_CONFORMANCE_SUITE_ROOT "${OASCPP_CONFORMANCE_SUITE_DIR}")
  else()
    # Pinned to the last revision that still ships the classic
    # tests/draft2020-12 layout; upstream later flattened the suite across
    # drafts, which this runner does not target.
    FetchContent_Declare(
      json_schema_test_suite
      GIT_REPOSITORY https://github.com/json-schema-org/JSON-Schema-Test-Suite.git
      GIT_TAG fd810321465662117598f38548e9fc080c668030
      GIT_SHALLOW FALSE)
    FetchContent_MakeAvailable(json_schema_test_suite)
    set(OASCPP_CONFORMANCE_SUITE_ROOT "${json_schema_test_suite_SOURCE_DIR}")
  endif()

  add_executable(oascpp_conformance_tests conformance_runner.cpp)
  target_link_libraries(oascpp_conformance_tests PRIVATE
    oascpp::oascpp
    GTest::gtest
    nlohmann_json::nlohmann_json)
  target_compile_definitions(oascpp_conformance_tests PRIVATE
    OASCPP_CONFORMANCE_SUITE_DIR="${OASCPP_CONFORMANCE_SUITE_ROOT}"
    OASCPP_METASCHEMA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/metaschema")

  if(MSVC)
    target_compile_options(oascpp_conformance_tests PRIVATE /W4)
  else()
    target_compile_options(oascpp_conformance_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  add_test(NAME oascpp_conformance_tests COMMAND oascpp_conformance_tests)
endif()
