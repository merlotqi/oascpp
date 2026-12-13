# Installing and consuming oascpp

This document covers installing the static library and using it from another
CMake project. For building the library itself, tests, examples, benchmarks, and
conformance checks, see [BUILD.md](BUILD.md).

## Requirements

- A C++17 compiler.
- CMake 3.16 or newer for `find_package()` and installation.
- The installed library must be compatible with the consuming compiler, standard
  library, and build type. A library built with sanitizers propagates sanitizer
  flags to consumers; do not install that build as a general-purpose package.

## Build and install

A release build without tests or examples is sufficient:

```sh
cmake -S . -B build-release \
  -DCMAKE_BUILD_TYPE=Release \
  -DOASCPP_BUILD_TESTS=OFF \
  -DOASCPP_BUILD_EXAMPLES=OFF
cmake --build build-release -j4
cmake --install build-release --prefix /path/to/prefix
```

Installation uses `GNUInstallDirs`, so the actual library directory can be `lib`
or `lib64` depending on the platform. The install tree contains:

- public headers under `include/oascpp/`;
- the static library under the install library directory;
- CMake package files under `<libdir>/cmake/oascpp/`:
  - `oascpp-config.cmake`;
  - `oascpp-config-version.cmake`;
  - `oascppTargets.cmake`.

Tests, examples, and benchmarks are not installed.

## Consume from CMake

Point `CMAKE_PREFIX_PATH` at the install prefix, then link the exported target:

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_app LANGUAGES CXX)

find_package(oascpp CONFIG REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE oascpp::oascpp)
```

Configure the consumer like this:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/prefix
cmake --build build
```

The imported target `oascpp::oascpp` provides:

- the public include directory;
- the C++17 compile requirement;
- the static library link dependency;
- any public sanitizer flags used when the package was built.

A version can be requested with `find_package(oascpp 0.9 CONFIG REQUIRED)`.
The generated version file uses `SameMajorVersion` compatibility.

## Manual linking

If you do not use CMake package files, compile with C++17, add the installed
include directory, and link the static library after your object files:

```sh
c++ -std=c++17 -I/path/to/prefix/include main.cpp \
  /path/to/prefix/lib/liboascpp.a -o my_app
```

On Windows, link against the generated `.lib` with a compatible runtime library
and the same sanitizer setting, if any.

## Parser adapters

The core library needs no JSON or YAML backend. The adapter headers are
self-detecting:

```cpp
#include <oascpp/adapters/nlohmann_json.hpp>
// or
#include <oascpp/adapters/yaml_cpp.hpp>
```

If the corresponding third-party header is not visible on the consumer's include
path, that adapter header compiles to nothing. To use an adapter, make the
dependency available to the consumer and link it yourself; the installed
`oascpp` package does not install or link third-party parsers.

For example, with an installed nlohmann/json package:

```cmake
find_package(nlohmann_json CONFIG QUIET)
if(nlohmann_json_FOUND)
  target_link_libraries(my_app PRIVATE nlohmann_json::nlohmann_json)
endif()
```

For yaml-cpp, link the target exported by your installation, commonly
`yaml-cpp::yaml-cpp` or `yaml-cpp`.

## Error handling

`Error::code` and `ValidationError::code` are `std::error_code`. Include the
domain header for the enums you compare against:

```cpp
#include <oascpp/error.hpp>              // CoreError, ErrorCondition
#include <oascpp/schema/error.hpp>       // schema::SchemaError
#include <oascpp/openapi/error.hpp>      // openapi::OpenApiError
#include <oascpp/binding/error.hpp>      // BindingError
```

Domain enums convert implicitly to `std::error_code`. For coarse checks across
domains, compare against `ErrorCondition`:

```cpp
if (result.error().code == oascpp::ErrorCondition::validation_error) {
  // handle any schema validation failure
}
```

User-defined `std::error_category` values returned from `bind_custom()` pass
through `DecodeResult<T>` unchanged, so application-specific error domains do
not need to be registered in oascpp.

## Recommended include pattern

```cpp
#include <oascpp/oascpp.hpp>                 // core umbrella
#include <oascpp/schema/schema.hpp>          // schema compiler + validator
#include <oascpp/openapi/openapi.hpp>        // OpenAPI semantic model + Document
#include <oascpp/binding.hpp>                // runtime and static bindings
```

Include only what you need. The umbrella headers are convenience entry points,
not requirements. For explicit error-code checks, include the relevant
`error.hpp` header listed above.

## License

The installed library is distributed under the MIT license. See
[`LICENSE`](LICENSE) in the source repository.
