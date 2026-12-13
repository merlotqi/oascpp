# CI/CD

`oascpp` uses GitHub Actions. The workflows live in
[`.github/workflows`](.github/workflows).

| Workflow | Trigger | Purpose |
| --- | --- | --- |
| [`ci.yml`](.github/workflows/ci.yml) | Push to `main` / `master`, pull request, manual | Cross-platform build and test, conformance, sanitizers, benchmarks, formatting |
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
`oascpp_example_quickstart_schema_only`, `oascpp_example_petstore`, and
`oascpp_example_user_registration`.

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

### Sanitizers

Runs on `ubuntu-latest` with Clang and `OASCPP_ENABLE_SANITIZERS=ON`. The job
runs `oascpp_tests` with ASan and UBSan enabled. MSVC sanitizer coverage is not
included because it requires additional flags for every static library.

### Benchmarks

Builds `oascpp_benchmarks` in Release mode and runs a short smoke pass with
`--benchmark_min_time=0.01s`. This verifies that benchmark code keeps compiling
without making CI timing-sensitive.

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
