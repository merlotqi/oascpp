# CI/CD

`oascpp` uses GitHub Actions. The workflows live in
[`.github/workflows`](.github/workflows).

| Workflow | Trigger | Purpose |
| --- | --- | --- |
| [`ci.yml`](.github/workflows/ci.yml) | Push to `main` / `master`, pull request, manual | Cross-platform build and test, conformance, sanitizers, ThreadSanitizer, benchmarks, fuzzing, no-RTTI / no-exceptions surface, formatting |
| [`release.yml`](.github/workflows/release.yml) | Push a `v*` tag | Build install trees, package artifacts, publish a GitHub Release |

No repository secrets are required. The release workflow uses the built-in
`GITHUB_TOKEN`; the workflow requests `contents: write` only for the publish job.
If an organization blocks workflow token permissions, enable read/write workflow
permissions for this repository.

## CI matrix

### `build-test`

| Runner | Compiler | Build type | Checks |
| --- | --- | --- | --- |
| `ubuntu-latest` | GCC | Debug | `oascpp_tests` + all example targets |
| `ubuntu-latest` | Clang | Debug | `oascpp_tests` + all example targets |
| `macos-latest` | AppleClang | Debug | `oascpp_tests` + all example targets |
| `windows-latest` | MSVC | Debug | `oascpp_tests` + all example targets |

Example targets are `oascpp_example_quickstart`,
`oascpp_example_quickstart_schema_only`, `oascpp_example_petstore`,
`oascpp_example_user_registration`, `oascpp_example_runtime_bindings`,
`oascpp_example_custom_bindings`, `oascpp_example_concurrent_requests`,
`oascpp_example_request_linear_algebra`, and `oascpp_example_colorcpp_theme`.
The Eigen- and colorcpp-based examples are registered when their dependency is
available; the `optional-dependencies` job always builds them.

Configure and test commands are deliberately close to the local workflow in
[BUILD.md](BUILD.md):

```sh
cmake -S . -B build -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_EXAMPLES=ON
cmake --build build --config Debug --parallel 4
ctest --test-dir build -C Debug --output-on-failure
```

`--config` and `-C` are ignored by single-configuration generators and required
by the Visual Studio generator, so the same commands work on every runner.

### Conformance

Runs on `ubuntu-latest` with `OASCPP_BUILD_CONFORMANCE_TESTS=ON` and examples
disabled. It fetches the pinned JSON Schema Test Suite revision and runs
`oascpp_conformance_tests`. Examples are disabled to avoid a duplicate
nlohmann/json FetchContent setup.

### Optional dependencies

Configures with `OASCPP_REQUIRE_OPTIONAL_DEPS=ON`, builds all tests and examples
against real nlohmann/json, yaml-cpp, Eigen3, GLM, and colorcpp dependencies, and
runs the suite, including the Eigen-backed `request_linear_algebra` and the
colorcpp-backed `colorcpp_theme` examples.
Configuration fails rather than compiling adapter or binding extension tests
into placeholders.

### Sanitizers

Runs on `ubuntu-latest` with Clang and `OASCPP_ENABLE_SANITIZERS=ON`. The job
runs `oascpp_tests` with ASan and UBSan enabled. MSVC sanitizer coverage is not
included because it requires additional flags for every static library.

### ThreadSanitizer

Runs on `ubuntu-latest` with GCC and `-fsanitize=thread`, building only the
concurrency tests: shared `Bindings` decoding (`oascpp_tests_binding`), the
dedicated shared-fixture suite (`oascpp_tests_concurrency`: shared compiled
schema and validation options, shared `Document`/`Target` decode through both
binding paths, shared compiled regex table, and a high-concurrency mixed
workload), and the three tests that validate compiled schemas and regex tables
from several threads (`oascpp_tests_ecma_262_regex_schema`,
`oascpp_tests_formats_regex`, `oascpp_tests_schema_session`). The job lowers
`vm.mmap_rnd_bits` first so TSan can map its shadow memory on newer kernels.

### Benchmarks

Builds `oascpp_benchmarks` (including the `BM_Concurrent*` 1/2/4/8-thread
scaling rows from `bench_concurrent.cpp`) and `oascpp_regex_benchmarks` in
Release mode and runs a short smoke pass with `--benchmark_min_time=0.01s`.
This verifies that benchmark code keeps compiling without making CI
timing-sensitive.

### Fuzzing

Builds the four harnesses from [`fuzz/`](fuzz) on `ubuntu-latest` with Clang,
`OASCPP_BUILD_FUZZERS=ON`, and `OASCPP_ENABLE_SANITIZERS=ON`, then runs each one
for 45 seconds against a writable corpus seeded from [`fuzz/corpus`](fuzz/corpus)
plus the example descriptions.

The job first asserts that `OASCPP_HAVE_LIBFUZZER` is set in the CMake cache. If
the runner has no libFuzzer runtime the targets fall back to the standalone
driver, which only replays each input once — a green job that did not actually
fuzz is worse than a red one, so it fails loudly instead. Crash artifacts go to
`build-fuzz/artifacts/` and are uploaded when the job fails.

Time budget per target is `-max_total_time=45`, so a full run adds roughly three
minutes on top of the build.

### No-RTTI and no-exceptions surface

Checks on `ubuntu-latest`:

1. Build the library with `-DCMAKE_CXX_FLAGS=-fno-rtti` to prove the static
   library itself does not depend on RTTI.
2. Compile a translation unit that includes
   `<oascpp/openapi/openapi.hpp>`, `<oascpp/binding/static_binding.hpp>`, and
   `<oascpp/schema/presets.hpp>` with `-fno-rtti -Werror`.
3. Build the library with `-fno-exceptions -fno-rtti`, then compile, link, and
   run a smoke program that exercises `DocumentBuilder::try_append()` /
   `try_append_member()`, static binding decode, and schema compile +
   validation with the ECMA-262 regex engine. This is what proves the library
   actually builds without exceptions; a header-only syntax check cannot catch
   `throw` or `try`/`catch` in `src/`.
4. Compile `<oascpp/binding.hpp>` with `-fno-rtti` and require it to fail with
   the `requires RTTI` `#error` rather than raw `typeid` diagnostics.
5. Compile `<oascpp/binding/static_binding.hpp>` followed by
   `<oascpp/binding/ext.hpp>` with no third-party include paths: the binding
   headers must not define `OASCPP_HAS_*` extension macros, and each extension
   must compile to nothing with `OASCPP_HAS_EIGEN == 0` and friends.

The OpenAPI layer used to require RTTI through `<oascpp/binding.hpp>`; these
checks are what keep that boundary from regressing.

### Formatting

Runs `prettier --check "**/*.json"` with Node.js 20, using
[`.prettierrc.json`](.prettierrc.json) and
[`.prettierignore`](.prettierignore).

## Release flow

1. Push an annotated tag, for example `git tag -a v0.9.0 -m "v0.9.0" && git push origin v0.9.0`.
2. `release.yml` builds and installs the library on Linux, macOS, and Windows.
3. Each install tree is packaged as `oascpp-<tag>-<platform>.tar.gz` or `.zip`.
4. Packages are uploaded as workflow artifacts.
5. The `publish` job downloads them and runs `gh release create` with generated
   release notes.

Artifacts are native to each runner; the workflow does not cross-compile. The
installed tree follows [INSTALL.md](INSTALL.md).

## Local reproduction

Use the same flags as CI before opening a pull request:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_EXAMPLES=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

For the full CI-equivalent set of local checks, see [BUILD.md](BUILD.md).

The two jobs that are easy to skip locally are the fuzz smoke run and the
no-RTTI compile check:

```sh
# Fuzzing: 45 s per harness, same flags as CI.
cmake -S . -B build-fuzz -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DOASCPP_BUILD_TESTS=OFF -DOASCPP_BUILD_EXAMPLES=OFF \
  -DOASCPP_BUILD_FUZZERS=ON -DOASCPP_ENABLE_SANITIZERS=ON
cmake --build build-fuzz --parallel 4
./build-fuzz/fuzz/oascpp_fuzz_schema -max_total_time=45 \
  build-fuzz/corpus/schema fuzz/corpus/schema

# No-RTTI surface.
cmake -S . -B build-no-rtti -DCMAKE_BUILD_TYPE=Release \
  -DOASCPP_BUILD_TESTS=OFF -DOASCPP_BUILD_EXAMPLES=OFF \
  -DCMAKE_CXX_FLAGS=-fno-rtti
cmake --build build-no-rtti --parallel 4

# No-exceptions library build (the smoke program lives in the no-rtti job).
cmake -S . -B build-no-exceptions -DCMAKE_BUILD_TYPE=Release \
  -DOASCPP_BUILD_TESTS=OFF -DOASCPP_BUILD_EXAMPLES=OFF \
  -DCMAKE_CXX_FLAGS="-fno-exceptions -fno-rtti"
cmake --build build-no-exceptions --parallel 4
```

On a toolchain without a libFuzzer runtime (Apple clang, for example) the same
command line still works: the standalone driver ignores the engine flags and
replays each corpus file once.

## Adding a platform or compiler

Add an entry to the `strategy.matrix.include` list in
[`ci.yml`](.github/workflows/ci.yml). Fields:

- `name`: display name in the Actions UI;
- `os`: GitHub-hosted runner label;
- `cmake_args`: extra configure flags, or an empty string for the platform default.

If the new runner uses a different CMake generator, keep the `--config Debug`
and `ctest -C Debug` arguments; they are safe for both single- and
multi-configuration generators.

For release packaging, add a matching entry to
[`release.yml`](.github/workflows/release.yml) with a unique `platform` name.
