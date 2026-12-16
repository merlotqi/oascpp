# The examples read their input with nlohmann/json. The top-level build resolves
# this target once for both tests and examples.
if(NOT OASCPP_NLOHMANN_JSON_TARGET)
  message(FATAL_ERROR "nlohmann/json is required to build examples but was not configured")
endif()

# Every example lives in its own folder with an openapi.json, a data directory
# and a main.cpp. The runner receives both paths; CTest registers it when the
# test tree is built.
function(oascpp_add_example name)
  set(target "oascpp_example_${name}")
  add_executable(${target} "${name}/main.cpp")
  target_link_libraries(${target} PRIVATE oascpp::oascpp ${OASCPP_NLOHMANN_JSON_TARGET})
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
oascpp_add_example(custom_bindings)
oascpp_add_example(concurrent_requests)
if(OASCPP_EIGEN_TARGET)
  oascpp_add_example(request_linear_algebra)
  target_link_libraries(oascpp_example_request_linear_algebra PRIVATE ${OASCPP_EIGEN_TARGET})
else()
  message(STATUS "Eigen3 not found; request_linear_algebra example will be skipped")
endif()
if(OASCPP_COLORCPP_TARGET)
  oascpp_add_example(colorcpp_theme)
  target_link_libraries(oascpp_example_colorcpp_theme PRIVATE ${OASCPP_COLORCPP_TARGET})
else()
  message(STATUS "colorcpp not found; colorcpp_theme example will be skipped")
endif()
