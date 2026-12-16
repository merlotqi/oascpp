include_guard(GLOBAL)

include(FetchContent)

# Fetches a CMake-based dependency that defines its own imported target.
function(oascpp_fetch_cmake_dependency name repository tag)
  FetchContent_Declare(
    ${name}
    GIT_REPOSITORY ${repository}
    GIT_TAG ${tag}
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(${name})
endfunction()

# Fetches a header-only dependency without running a nested CMake project.
function(oascpp_fetch_header_only_dependency name repository tag)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.18)
    FetchContent_Declare(
      ${name}
      GIT_REPOSITORY ${repository}
      GIT_TAG ${tag}
      GIT_SHALLOW TRUE
      SOURCE_SUBDIR oascpp-no-cmake-subdirectory)
    FetchContent_MakeAvailable(${name})
  else()
    FetchContent_Declare(
      ${name}
      GIT_REPOSITORY ${repository}
      GIT_TAG ${tag}
      GIT_SHALLOW TRUE)
    FetchContent_GetProperties(${name})
    if(NOT ${name}_POPULATED)
      FetchContent_Populate(${name})
    endif()
  endif()
  set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

function(oascpp_find_eigen_target out_var)
  if(TARGET Eigen3::Eigen)
    set(${out_var} Eigen3::Eigen PARENT_SCOPE)
  elseif(TARGET Eigen3::Eigen3)
    set(${out_var} Eigen3::Eigen3 PARENT_SCOPE)
  elseif(TARGET eigen)
    set(${out_var} eigen PARENT_SCOPE)
  endif()
endfunction()

function(oascpp_find_glm_target out_var)
  if(TARGET glm::glm)
    set(${out_var} glm::glm PARENT_SCOPE)
  elseif(TARGET glm::glm-header-only)
    set(${out_var} glm::glm-header-only PARENT_SCOPE)
  elseif(TARGET glm)
    set(${out_var} glm PARENT_SCOPE)
  endif()
endfunction()

function(oascpp_find_colorcpp_target out_var)
  if(TARGET colorcpp::colorcpp)
    set(${out_var} colorcpp::colorcpp PARENT_SCOPE)
  elseif(TARGET colorcpp)
    set(${out_var} colorcpp PARENT_SCOPE)
  endif()
endfunction()

function(oascpp_find_yaml_cpp_target out_var)
  if(TARGET yaml-cpp::yaml-cpp)
    set(${out_var} yaml-cpp::yaml-cpp PARENT_SCOPE)
  elseif(TARGET yaml-cpp)
    set(${out_var} yaml-cpp PARENT_SCOPE)
  endif()
endfunction()

# Resolves optional third-party targets once for the test, example, and fuzzer
# trees.
# With OASCPP_REQUIRE_OPTIONAL_DEPS=ON, missing packages are fetched at pinned
# versions and configuration fails if a required target is still unavailable.
function(oascpp_resolve_optional_dependencies)
  set(oascpp_nlohmann_target "")
  set(oascpp_yaml_target "")
  set(oascpp_eigen_target "")
  set(oascpp_glm_target "")
  set(oascpp_colorcpp_target "")

  if(NOT OASCPP_BUILD_TESTS AND NOT OASCPP_BUILD_EXAMPLES AND NOT OASCPP_BUILD_FUZZERS)
    set(OASCPP_NLOHMANN_JSON_TARGET "" PARENT_SCOPE)
    set(OASCPP_YAML_CPP_TARGET "" PARENT_SCOPE)
    set(OASCPP_EIGEN_TARGET "" PARENT_SCOPE)
    set(OASCPP_GLM_TARGET "" PARENT_SCOPE)
    set(OASCPP_COLORCPP_TARGET "" PARENT_SCOPE)
    return()
  endif()

  set(oascpp_require_nlohmann_json FALSE)
  if(OASCPP_BUILD_EXAMPLES OR OASCPP_BUILD_FUZZERS OR
     (OASCPP_BUILD_TESTS AND
      (OASCPP_REQUIRE_OPTIONAL_DEPS OR OASCPP_BUILD_CONFORMANCE_TESTS)))
    set(oascpp_require_nlohmann_json TRUE)
  endif()

  if(TARGET nlohmann_json::nlohmann_json)
    set(oascpp_nlohmann_target nlohmann_json::nlohmann_json)
  else()
    find_package(nlohmann_json QUIET)
    if(TARGET nlohmann_json::nlohmann_json)
      set(oascpp_nlohmann_target nlohmann_json::nlohmann_json)
    endif()
  endif()
  if(NOT oascpp_nlohmann_target AND oascpp_require_nlohmann_json)
    oascpp_fetch_cmake_dependency(
      nlohmann_json
      https://github.com/nlohmann/json.git
      v3.11.3)
    if(TARGET nlohmann_json::nlohmann_json)
      set(oascpp_nlohmann_target nlohmann_json::nlohmann_json)
    endif()
  endif()
  if(oascpp_require_nlohmann_json AND NOT oascpp_nlohmann_target)
    message(FATAL_ERROR "nlohmann/json is required for tests, examples, or fuzzers but could not be configured")
  endif()

  if(OASCPP_BUILD_TESTS)
    oascpp_find_yaml_cpp_target(oascpp_yaml_target)
    if(NOT oascpp_yaml_target)
      find_package(yaml-cpp QUIET)
      oascpp_find_yaml_cpp_target(oascpp_yaml_target)
    endif()
    if(NOT oascpp_yaml_target AND OASCPP_REQUIRE_OPTIONAL_DEPS)
      set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
      set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
      set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
      set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
      oascpp_fetch_cmake_dependency(
        yaml-cpp
        https://github.com/jbeder/yaml-cpp.git
        yaml-cpp-0.9.0)
      oascpp_find_yaml_cpp_target(oascpp_yaml_target)
    endif()
    if(OASCPP_REQUIRE_OPTIONAL_DEPS AND NOT oascpp_yaml_target)
      message(FATAL_ERROR "OASCPP_REQUIRE_OPTIONAL_DEPS is ON, but yaml-cpp could not be configured")
    endif()
    if(NOT oascpp_yaml_target AND NOT OASCPP_REQUIRE_OPTIONAL_DEPS)
      message(STATUS "yaml-cpp not found; yaml-cpp adapter tests will use placeholder coverage")
    endif()
  endif()

  if(OASCPP_BUILD_TESTS OR OASCPP_BUILD_EXAMPLES)
    oascpp_find_eigen_target(oascpp_eigen_target)
    if(NOT oascpp_eigen_target)
      find_package(Eigen3 QUIET)
      oascpp_find_eigen_target(oascpp_eigen_target)
    endif()
    if(NOT oascpp_eigen_target AND OASCPP_REQUIRE_OPTIONAL_DEPS)
      oascpp_fetch_header_only_dependency(
        oascpp_eigen
        https://gitlab.com/libeigen/eigen.git
        3.4.0)
      add_library(oascpp_eigen_header_only INTERFACE)
      target_include_directories(oascpp_eigen_header_only SYSTEM INTERFACE ${oascpp_eigen_SOURCE_DIR})
      set(oascpp_eigen_target oascpp_eigen_header_only)
    endif()
    if(OASCPP_REQUIRE_OPTIONAL_DEPS AND NOT oascpp_eigen_target)
      message(FATAL_ERROR "OASCPP_REQUIRE_OPTIONAL_DEPS is ON, but Eigen3 could not be configured")
    endif()
    if(NOT oascpp_eigen_target AND NOT OASCPP_REQUIRE_OPTIONAL_DEPS)
      message(STATUS "Eigen3 not found; binding extension Eigen tests and the request_linear_algebra example will be skipped")
    endif()
  endif()

  if(OASCPP_BUILD_TESTS OR OASCPP_BUILD_EXAMPLES)
    oascpp_find_colorcpp_target(oascpp_colorcpp_target)
    if(NOT oascpp_colorcpp_target)
      find_package(colorcpp QUIET)
      oascpp_find_colorcpp_target(oascpp_colorcpp_target)
    endif()
    if(NOT oascpp_colorcpp_target AND OASCPP_REQUIRE_OPTIONAL_DEPS)
      oascpp_fetch_header_only_dependency(
        oascpp_colorcpp
        https://github.com/merlotqi/colorcpp.git
        v1.0.8)
      add_library(oascpp_colorcpp_header_only INTERFACE)
      target_include_directories(oascpp_colorcpp_header_only SYSTEM INTERFACE ${oascpp_colorcpp_SOURCE_DIR}/include)
      if(WIN32)
        target_compile_definitions(oascpp_colorcpp_header_only INTERFACE _USE_MATH_DEFINES)
      endif()
      if(MSVC)
        target_compile_options(oascpp_colorcpp_header_only INTERFACE /utf-8)
      endif()
      set(oascpp_colorcpp_target oascpp_colorcpp_header_only)
    endif()
    if(OASCPP_REQUIRE_OPTIONAL_DEPS AND NOT oascpp_colorcpp_target)
      message(FATAL_ERROR "OASCPP_REQUIRE_OPTIONAL_DEPS is ON, but colorcpp could not be configured")
    endif()
    if(NOT oascpp_colorcpp_target AND NOT OASCPP_REQUIRE_OPTIONAL_DEPS)
      message(STATUS "colorcpp not found; binding extension colorcpp tests and the colorcpp_theme example will be skipped")
    endif()
  endif()

  if(OASCPP_BUILD_TESTS)
    oascpp_find_glm_target(oascpp_glm_target)
    if(NOT oascpp_glm_target)
      find_package(glm QUIET)
      oascpp_find_glm_target(oascpp_glm_target)
    endif()
    if(NOT oascpp_glm_target AND OASCPP_REQUIRE_OPTIONAL_DEPS)
      oascpp_fetch_header_only_dependency(
        oascpp_glm
        https://github.com/g-truc/glm.git
        1.0.1)
      add_library(oascpp_glm_header_only INTERFACE)
      target_include_directories(oascpp_glm_header_only SYSTEM INTERFACE ${oascpp_glm_SOURCE_DIR})
      set(oascpp_glm_target oascpp_glm_header_only)
    endif()
    if(OASCPP_REQUIRE_OPTIONAL_DEPS AND NOT oascpp_glm_target)
      message(FATAL_ERROR "OASCPP_REQUIRE_OPTIONAL_DEPS is ON, but GLM could not be configured")
    endif()
    if(NOT oascpp_glm_target AND NOT OASCPP_REQUIRE_OPTIONAL_DEPS)
      message(STATUS "GLM not found; binding extension GLM tests will be skipped")
    endif()

  endif()

  set(OASCPP_NLOHMANN_JSON_TARGET "${oascpp_nlohmann_target}" PARENT_SCOPE)
  set(OASCPP_YAML_CPP_TARGET "${oascpp_yaml_target}" PARENT_SCOPE)
  set(OASCPP_EIGEN_TARGET "${oascpp_eigen_target}" PARENT_SCOPE)
  set(OASCPP_GLM_TARGET "${oascpp_glm_target}" PARENT_SCOPE)
  set(OASCPP_COLORCPP_TARGET "${oascpp_colorcpp_target}" PARENT_SCOPE)
endfunction()
