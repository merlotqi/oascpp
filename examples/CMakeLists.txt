# The examples read their input with nlohmann/json.
if(NOT TARGET nlohmann_json::nlohmann_json)
  find_package(nlohmann_json QUIET)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)
  include(FetchContent)
  FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# Every example lives in its own folder with an openapi.json, a data directory
# and a main.cpp. The runner receives both paths; CTest registers it when the
# test tree is built.
function(oascpp_add_example name)
  set(target "oascpp_example_${name}")
  add_executable(${target} "${name}/main.cpp")
  target_link_libraries(${target} PRIVATE oascpp::oascpp nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(OASCPP_BUILD_TESTS)
    add_test(
      NAME ${target}
      COMMAND ${target}
        "${CMAKE_CURRENT_SOURCE_DIR}/${name}/openapi.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/${name}/data")
  endif()
endfunction()

oascpp_add_example(quickstart)
oascpp_add_example(quickstart_schema_only)
oascpp_add_example(petstore)
oascpp_add_example(user_registration)
oascpp_add_example(runtime_bindings)
