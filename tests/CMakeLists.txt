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

add_executable(oascpp_tests
  binding_fixture.cpp
  test_binding.cpp
  test_static_binding.cpp
  test_value.cpp
  test_json_pointer.cpp
  test_error.cpp
  test_formats_regex.cpp
  test_regex_engine.cpp
  test_ecma_262_regex_schema.cpp
  test_result.cpp
  test_nlohmann_json.cpp
  test_yaml_cpp.cpp
  test_schema.cpp
  test_schema_2020_12.cpp
  test_schema_session.cpp
  test_schema_resources.cpp
  test_schema_inspect.cpp
  test_schema_extensions.cpp
  test_schema_openapi30.cpp
  test_uri.cpp
  test_openapi_document.cpp
  test_openapi_3_2.cpp)

target_link_libraries(oascpp_tests PRIVATE oascpp::oascpp GTest::gtest_main)

if(MSVC)
  target_compile_options(oascpp_tests PRIVATE /W4)
else()
  target_compile_options(oascpp_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Optional: the nlohmann/json adapter compiles out cleanly when the dependency is
# missing, so this lookup is not required for the build to succeed.
find_package(nlohmann_json QUIET)
if(nlohmann_json_FOUND)
  target_link_libraries(oascpp_tests PRIVATE nlohmann_json::nlohmann_json)
endif()

# Optional: the yaml-cpp adapter compiles out cleanly when the dependency is
# missing, so this lookup is not required for the build to succeed.
find_package(yaml-cpp QUIET)
if(yaml-cpp_FOUND)
  if(TARGET yaml-cpp::yaml-cpp)
    target_link_libraries(oascpp_tests PRIVATE yaml-cpp::yaml-cpp)
  elseif(TARGET yaml-cpp)
    target_link_libraries(oascpp_tests PRIVATE yaml-cpp)
  endif()
endif()

add_test(NAME oascpp_tests COMMAND oascpp_tests)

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
