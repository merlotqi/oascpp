# Building oascpp

`oascpp` is a static C++17 library. CMake 3.16 or newer configures all build
targets; tests, examples, conformance checks, and benchmarks are optional.

## Prerequisites

- A C++17 compiler.
- CMake 3.16 or newer.
- Git and network access on the first configure when FetchContent is needed:
  - tests fetch GoogleTest 1.16.0;
  - examples fetch nlohmann/json v3.11.3 if no installed package is found;
  - conformance tests fetch nlohmann/json and the pinned JSON Schema Test Suite;
  - fuzzers fetch nlohmann/json v3.11.3 if no installed package is found;
  - benchmarks fetch Google Benchmark v1.9.1 if no installed package is found.
- Optional installed packages used by adapter and binding extension tests:
  - `nlohmann_json`;
  - `yaml-cpp`;
  - `Eigen3` (binding extension tests and the `request_linear_algebra` example);
  - `GLM`;
  - `colorcpp` (binding extension tests and the `colorcpp_theme` example).
  - Set `OASCPP_REQUIRE_OPTIONAL_DEPS=ON` to fetch pinned versions for the
    enabled tests, examples, and fuzzers when packages are unavailable and fail
    configuration unless every required dependency can be configured.

An installed package or a local checkout can satisfy these dependencies, so
network access is not mandatory after the dependencies are available.

## Standard development build

From the repository root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_EXAMPLES=ON
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

The library itself has no third-party dependency and can be built alone:

```sh
cmake -S . -B build-lib \
  -DOASCPP_BUILD_TESTS=OFF -DOASCPP_BUILD_EXAMPLES=OFF
cmake --build build-lib -j4
```

## CMake options

| Option | Default | Purpose |
| --- | --- | --- |
| `OASCPP_ENABLE_WARNINGS` | `ON` | Enable strict compiler warnings |
| `OASCPP_ENABLE_SANITIZERS` | `OFF` | Add ASan/UBSan flags to `oascpp` and its consumers |
| `OASCPP_BUILD_TESTS` | `ON` | Build `oascpp_tests` and register CTest targets |
| `OASCPP_REQUIRE_OPTIONAL_DEPS` | `OFF` | Fetch and require optional dependencies: nlohmann/json; tests also yaml-cpp and GLM; Eigen3 and colorcpp are also used by their examples |
| `OASCPP_BUILD_CONFORMANCE_TESTS` | `OFF` | Build the official JSON Schema conformance runner |
| `OASCPP_CONFORMANCE_SUITE_DIR` | empty | Use an existing JSON Schema Test Suite checkout |
| `OASCPP_BUILD_EXAMPLES` | `ON` | Build the example runners |
| `OASCPP_BUILD_BENCHMARKS` | `OFF` | Build the Google Benchmark micro-benchmark suite |
| `OASCPP_BUILD_FUZZERS` | `OFF` | Build the libFuzzer harnesses under `fuzz/` |

Options are read at configure time. Use separate build directories when you need
different option sets.

## Targets

| Target | Description |
| --- | --- |
| `oascpp` | Static library; alias `oascpp::oascpp` |
| `oascpp_tests` | Unit tests; registered when `OASCPP_BUILD_TESTS=ON` |
| `oascpp_example_quickstart` | Minimal operation-based `Target` example |
| `oascpp_example_quickstart_schema_only` | Minimal component-schema-only `Target` example |
| `oascpp_example_petstore` | Petstore example runner |
| `oascpp_example_user_registration` | Validate-and-decode example runner |
| `oascpp_example_runtime_bindings` | One struct decoded through two runtime `Bindings` field maps |
| `oascpp_example_custom_bindings` | Compile-time and runtime custom value decoders (`BindingValueCodec`, `bind_inline_codec`, `bind_fixed_matrix`, `bind_custom`) |
| `oascpp_example_request_linear_algebra` | JSON arrays decoded into Eigen matrices and vectors, then transformed with Eigen (built when Eigen3 is found) |
| `oascpp_example_colorcpp_theme` | CSS color strings and channel arrays decoded into colorcpp values, then blended/converted with colorcpp (built when colorcpp is found) |
| `oascpp_example_concurrent_requests` | Worker pool validating and decoding the same request stream against one shared `Document`, `Target`, and `const Bindings` registry |
| `oascpp_conformance_tests` | Optional official `draft2020-12` runner |
| `oascpp_benchmarks` | Optional validation/decode micro-benchmark executable (includes `BM_Concurrent*` thread-scaling rows) |
| `oascpp_regex_benchmarks` | Optional regex-engine benchmark executable |

Example tests are registered only when both `OASCPP_BUILD_EXAMPLES=ON` and
`OASCPP_BUILD_TESTS=ON`.

## Running the examples

After a standard build:

```sh
ctest --test-dir build -R oascpp_example --output-on-failure
```

Or run one example directly from the repository root:

```sh
./build/examples/oascpp_example_quickstart \
  examples/quickstart/openapi.json \
  examples/quickstart/data

./build/examples/oascpp_example_quickstart_schema_only \
  examples/quickstart_schema_only/openapi.json \
  examples/quickstart_schema_only/data

./build/examples/oascpp_example_user_registration \
  examples/user_registration/openapi.json \
  examples/user_registration/data

./build/examples/oascpp_example_runtime_bindings \
  examples/runtime_bindings/openapi.json \
  examples/runtime_bindings/data

./build/examples/oascpp_example_custom_bindings \
  examples/custom_bindings/openapi.json \
  examples/custom_bindings/data

./build/examples/oascpp_example_request_linear_algebra \
  examples/request_linear_algebra/openapi.json \
  examples/request_linear_algebra/data

./build/examples/oascpp_example_colorcpp_theme \
  examples/colorcpp_theme/openapi.json \
  examples/colorcpp_theme/data

./build/examples/oascpp_example_concurrent_requests \
  examples/concurrent_requests/openapi.json \
  examples/concurrent_requests/data
```

Each example directory contains an `openapi.json`, a `data/` directory, and a
`main.cpp` runner. The schema-only quickstart is a sibling directory,
`examples/quickstart_schema_only/`, and is registered as a separate CTest target.

`oascpp_example_runtime_bindings` names its case files
`<dialect>-<expectation>[-<code>].json`, where `dialect` selects the `Order` or
`LegacyOrder` schema and `expectation` is `valid`, `invalid` (the schema must
reject it) or `decode` (the schema accepts it but the binding must reject it).

`oascpp_example_custom_bindings` decodes a `ThemeRequest` using four custom value
types. All four have compile-time `BindingValueCodec` specialisations used by the
registry-free `OASCPP_STATIC_BIND` path; the same types are also registered at
runtime with `bind_inline_codec()`, `bind_fixed_matrix()`, and `bind_custom()`.
Valid inputs must decode identically through both paths. Its case files are named
`valid-*`, `invalid-schema-*` (rejected by schema validation), or
`invalid-binding-*` (rejected by a custom decoder).

`oascpp_example_request_linear_algebra` works with plain JSON arrays: the
frontend payload carries a 3x3 matrix, a 3D translation vector, and a batch of
3D points, while the C++ struct stores them as `Eigen::Matrix3d`,
`Eigen::Vector3d`, and `std::vector<Eigen::Vector3d>`. The example is only
configured when an Eigen3 target is available, or when
`OASCPP_REQUIRE_OPTIONAL_DEPS=ON` fetches it.

`oascpp_example_colorcpp_theme` decodes a theme request into
`colorcpp::core::rgba8_t` and `colorcpp::core::rgbf_t` from CSS Color 4 strings
(hex, named colors, `rgb()`, `hsl()`, `oklch()`, ...) and channel arrays. It then
uses colorcpp's blend, conversion, and accessibility helpers to report a blended
color, HSL channels, and a WCAG contrast ratio. The example is only configured
when a colorcpp target is available, or when `OASCPP_REQUIRE_OPTIONAL_DEPS=ON`
fetches it.

`oascpp_example_concurrent_requests` builds one `Target` and one `const
Bindings` registry, computes a single-threaded reference for every input, then
runs a worker pool (2-8 threads, sized from `std::thread::hardware_concurrency()`)
that validates and decodes the same request stream through both
`Target::decode<OrderRequest>(input)` and
`Target::decode<OrderRequest>(input, bindings)`. Every worker must match the
reference and report identical error codes for rejected inputs; the runner
exits non-zero on any mismatch.

## Conformance tests

The official [JSON Schema Test Suite](https://github.com/json-schema-org/JSON-Schema-Test-Suite)
runner is off by default because it adds FetchContent downloads.

```sh
cmake -S . -B build-conformance \
  -DOASCPP_BUILD_TESTS=ON \
  -DOASCPP_BUILD_CONFORMANCE_TESTS=ON
cmake --build build-conformance -j4
ctest --test-dir build-conformance --output-on-failure
```

To use an existing checkout and skip the suite download:

```sh
cmake -S . -B build-conformance \
  -DOASCPP_BUILD_TESTS=ON \
  -DOASCPP_BUILD_CONFORMANCE_TESTS=ON \
  -DOASCPP_CONFORMANCE_SUITE_DIR=/path/to/JSON-Schema-Test-Suite
```

The runner pins the last upstream revision that still ships the classic
`tests/draft2020-12/` layout. Every required file must pass with no skips.
Optional suites also run, including `ecmascript-regex` and `non-bmp-regex`,
which exercise the built-in ECMA-262 engine. Out-of-scope cases are listed as
explicit, documented `GTEST_SKIP` entries. Individual cases can be isolated with
GoogleTest filters:

```sh
./build-conformance/tests/oascpp_conformance_tests \
  --gtest_filter='Draft202012/ConformanceTest.validates/unevaluatedProperties_*'
```

## Benchmarks

Two optional Google Benchmark executables are built when
`OASCPP_BUILD_BENCHMARKS=ON`. `oascpp_benchmarks` measures validation and decode
hot paths, including flag-mode validation, large-object property lookup, runtime
`Bindings` vs. compile-time `oascpp::decode<T>`, and OpenAPI validate-and-decode.
Its `bench_concurrent.cpp` rows (`BM_Concurrent*`) build every fixture once and
run it on 1, 2, 4, and 8 threads, covering validation (valid and invalid
instances), static and runtime decode, OpenAPI target decode, and direct
compiled-regex matching; compare `items/s` across the thread counts to read the
scaling of the shared, lock-free read paths.
`oascpp_regex_benchmarks` isolates regex costs — table construction, direct
matching, whole-schema validation, threaded validation, Unicode property
classes, and pathological patterns — and pairs `BM_Ecma262*` rows with `BM_Std*`
rows wherever both engines can express the pattern. The `std::regex` rows are
baselines only; that engine is opt-in and deprecated for new code.

```sh
cmake -S . -B build-release \
  -DCMAKE_BUILD_TYPE=Release \
  -DOASCPP_BUILD_TESTS=OFF \
  -DOASCPP_BUILD_EXAMPLES=OFF \
  -DOASCPP_BUILD_BENCHMARKS=ON
cmake --build build-release --target oascpp_benchmarks oascpp_regex_benchmarks -j4
./build-release/benchmarks/oascpp_benchmarks
./build-release/benchmarks/oascpp_regex_benchmarks
```

CMake uses an installed `benchmark` package when available; otherwise it fetches
Google Benchmark v1.9.1. Standard Google Benchmark flags are supported, for
example:

```sh
./build-release/benchmarks/oascpp_benchmarks --benchmark_filter=BM_Decode
./build-release/benchmarks/oascpp_benchmarks --benchmark_filter=BM_Concurrent
./build-release/benchmarks/oascpp_regex_benchmarks --benchmark_filter=BM_Ecma262PrecompiledThreads
./build-release/benchmarks/oascpp_regex_benchmarks --benchmark_format=json
```

Counterparts that name both engines can be filtered together, e.g.
`--benchmark_filter='BM_.*CatastrophicFair'`.

## Fuzzing

The harnesses under `fuzz/` feed untrusted bytes into the parts of the library
that consume untrusted input: reference-token escaping, schema compilation plus
validation, and the OpenAPI document compiler.

```sh
cmake -S . -B build-fuzz \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DOASCPP_BUILD_TESTS=OFF \
  -DOASCPP_BUILD_EXAMPLES=OFF \
  -DOASCPP_BUILD_FUZZERS=ON \
  -DOASCPP_ENABLE_SANITIZERS=ON
cmake --build build-fuzz --target oascpp_fuzz_schema oascpp_fuzz_regex -j4
./build-fuzz/fuzz/oascpp_fuzz_schema -max_total_time=60 \
  build-fuzz/corpus/schema fuzz/corpus/schema
```

The first corpus directory is writable and collects inputs that reach new
coverage; the second holds the committed seeds in `fuzz/corpus/` and is never
modified. libFuzzer creates the writable directory on first use, and the
standalone driver skips it when it does not exist yet, so both modes accept the
same command line and the build tree stays the only place a run writes to.

`OASCPP_ENABLE_SANITIZERS=ON` matters: the sanitizer flags propagate from the
library target to the harnesses, so enabling it is what instruments the code
under test rather than only the driver.

Each target exposes the standard `LLVMFuzzerTestOneInput` entry point. When the
toolchain has a libFuzzer runtime (`-fsanitize=fuzzer` compiles *and links*), the
harnesses are built with it. Otherwise — notably Apple clang, which accepts the
flag but ships no `libclang_rt.fuzzer_*` — the same targets link
`fuzz/standalone_main.cpp` instead and can be run over individual files:

```sh
./build-fuzz/fuzz/oascpp_fuzz_openapi examples/quickstart/openapi.json
cat some-input.json | ./build-fuzz/fuzz/oascpp_fuzz_schema
```

The standalone driver runs each input once; you lose the mutation loop, not the
ability to replay a crashing input or run a corpus in CI. It also ignores
engine flags such as `-max_total_time=60`, so a command line written for a real
fuzzing run replays the inputs instead of treating the flag as a file name.

| Target | Covers |
| --- | --- |
| `oascpp_fuzz_json_pointer` | RFC 6901 escape/unescape round-trip and totality |
| `oascpp_fuzz_schema` | JSON → schema compile → validate/evaluate |
| `oascpp_fuzz_openapi` | JSON → OpenAPI 3.0/3.1/3.2 compile → lookup → target validation |

Seed inputs live in `fuzz/corpus/<target>/`. They are excluded from the prettier
check because some are deliberately malformed. CI runs all four harnesses; see
[CI.md](CI.md).

## Sanitizers

Configure a separate tree with ASan and UBSan enabled:

```sh
cmake -S . -B build-sanitized \
  -DOASCPP_ENABLE_SANITIZERS=ON \
  -DOASCPP_BUILD_TESTS=ON
cmake --build build-sanitized -j4
ctest --test-dir build-sanitized --output-on-failure
```

On non-MSVC compilers this adds `-fsanitize=address,undefined` and
`-fno-omit-frame-pointer` to the library target and propagates them to consumers.

MSVC implements only AddressSanitizer. Every static library linked into the
tests, including GoogleTest, must be built with the same flag, so that tree also
needs:

```sh
cmake -S . -B build-sanitized-msvc \
  -DOASCPP_ENABLE_SANITIZERS=ON \
  -DOASCPP_BUILD_TESTS=ON \
  -DCMAKE_CXX_FLAGS=/fsanitize=address
```

## Formatting

JSON fixtures follow [`.prettierrc.json`](.prettierrc.json). Check them with:

```sh
npx prettier --check "**/*.json"
```

## Installing

To install the library and CMake package files, see [INSTALL.md](INSTALL.md).
