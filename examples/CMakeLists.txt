# The examples program reads its input with nlohmann/json.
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

add_executable(oascpp_examples main.cpp)
target_link_libraries(oascpp_examples PRIVATE oascpp::oascpp nlohmann_json::nlohmann_json)

if(MSVC)
  target_compile_options(oascpp_examples PRIVATE /W4)
else()
  target_compile_options(oascpp_examples PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(OASCPP_BUILD_TESTS)
  add_test(
    NAME oascpp_examples
    COMMAND oascpp_examples
      "${CMAKE_CURRENT_SOURCE_DIR}/openapi.json"
      "${CMAKE_CURRENT_SOURCE_DIR}/data/petstore-cases.json")
endif()
