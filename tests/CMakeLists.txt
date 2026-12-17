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

# Optional third-party targets are resolved once by the top-level CMakeLists.
# Adapter tests compile to placeholder checks when their optional target is
# absent; Eigen, GLM, and colorcpp tests are only registered when their target
# exists.

# One executable and one CTest entry per test source. Adding a case only needs a
# new oascpp_add_unit_test() line below; nothing else in this file changes.
# Target names keep the oascpp_tests_ prefix so `ctest -R oascpp_tests` still
# selects the whole unit-test suite.
function(oascpp_add_unit_test target)
  add_executable(${target} ${ARGN})
  target_link_libraries(${target} PRIVATE oascpp::oascpp GTest::gtest_main)

  if(MSVC)
    # Test sources contain UTF-8 string literals; compile them as UTF-8 on every
    # locale so narrow literals match the UTF-8 input the library decodes.
    target_compile_options(${target} PRIVATE /W4 /utf-8)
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
oascpp_add_unit_test(oascpp_tests_concurrency test_concurrency.cpp)
oascpp_add_unit_test(oascpp_tests_static_binding test_static_binding.cpp)
oascpp_add_unit_test(oascpp_tests_binding_codec test_binding_codec.cpp allocation_counter.cpp)
if(OASCPP_EIGEN_TARGET)
  oascpp_add_unit_test(oascpp_tests_binding_eigen test_binding_eigen.cpp allocation_counter.cpp)
  target_link_libraries(oascpp_tests_binding_eigen PRIVATE ${OASCPP_EIGEN_TARGET})
endif()
if(OASCPP_GLM_TARGET)
  oascpp_add_unit_test(oascpp_tests_binding_glm test_binding_glm.cpp allocation_counter.cpp)
  target_link_libraries(oascpp_tests_binding_glm PRIVATE ${OASCPP_GLM_TARGET})
endif()
if(OASCPP_COLORCPP_TARGET)
  oascpp_add_unit_test(oascpp_tests_binding_colorcpp test_binding_colorcpp.cpp allocation_counter.cpp)
  target_link_libraries(oascpp_tests_binding_colorcpp PRIVATE ${OASCPP_COLORCPP_TARGET})
endif()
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

# Standalone audit edge-case reproduction runner (`oascpp_audit_edge_cases`).
# Built alongside tests so findings can be reproduced and tracked as fixes land;
# opt into CTest via -DOASCPP_ENABLE_AUDIT_CTEST=ON once cases are resolved.
option(OASCPP_ENABLE_AUDIT_CTEST "Register oascpp_audit_edge_cases in CTest" ON)
add_executable(oascpp_audit_edge_cases test_audit_edge_cases.cpp)
target_link_libraries(oascpp_audit_edge_cases PRIVATE oascpp::oascpp GTest::gtest_main)
if(MSVC)
  target_compile_options(oascpp_audit_edge_cases PRIVATE /W4 /utf-8)
else()
  target_compile_options(oascpp_audit_edge_cases PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(OASCPP_NLOHMANN_JSON_TARGET)
  target_link_libraries(oascpp_audit_edge_cases PRIVATE ${OASCPP_NLOHMANN_JSON_TARGET})
endif()
if(OASCPP_YAML_CPP_TARGET)
  target_link_libraries(oascpp_audit_edge_cases PRIVATE ${OASCPP_YAML_CPP_TARGET})
endif()
if(OASCPP_ENABLE_AUDIT_CTEST)
  add_test(NAME oascpp_audit_edge_cases COMMAND oascpp_audit_edge_cases)
endif()

if(OASCPP_BUILD_CONFORMANCE_TESTS)
  if(NOT OASCPP_NLOHMANN_JSON_TARGET)
    message(FATAL_ERROR "OASCPP_BUILD_CONFORMANCE_TESTS requires nlohmann/json")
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
    ${OASCPP_NLOHMANN_JSON_TARGET})
  target_compile_definitions(oascpp_conformance_tests PRIVATE
    OASCPP_CONFORMANCE_SUITE_DIR="${OASCPP_CONFORMANCE_SUITE_ROOT}"
    OASCPP_METASCHEMA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/metaschema")

  if(MSVC)
    target_compile_options(oascpp_conformance_tests PRIVATE /W4 /utf-8)
  else()
    target_compile_options(oascpp_conformance_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  add_test(NAME oascpp_conformance_tests COMMAND oascpp_conformance_tests)
endif()
