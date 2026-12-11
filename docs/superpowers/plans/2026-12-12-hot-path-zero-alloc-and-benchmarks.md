# Validation Hot-Path Zero-Allocation & Micro-Benchmarks Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship `oascpp` `0.9.0` with stack-buffered `SmallVector`, zero-copy `ValidationOptions` in `ValidationRun`, compile-time sorted `properties` binary search, and an opt-in zero-dependency micro-benchmark suite measuring latency and allocations/op.

**Architecture:** Add a tiny UB-free `oascpp::detail::SmallVector<T, N>` (stack `std::array<T, N>` + overflow `std::vector<T>`) used by `ValidationRun` and `DecodeContext`. Borrow `const ValidationOptions&` inside `ValidationRun` and free `schema::validate`/`evaluate`. Sort `properties` slices at compile time and binary-search slices with >8 entries.

**Tech Stack:** C++17, zero third-party deps, CMake 3.16+, GoogleTest v1.16.0, ASan/UBSan.

**Design Spec:** `docs/superpowers/specs/2026-12-12-hot-path-zero-alloc-and-benchmarks-design.md`

---

### Task 1: `SmallVector<T, N>` + Zero-Copy `ValidationOptions` in `ValidationRun` & `DecodeContext`

**Files:**
- Create: `include/oascpp/detail/small_vector.hpp`
- Modify: `include/oascpp/binding/detail/decode_helpers.hpp` (use `SmallVector<DecodeLocationToken, 32>` in `DecodeContext`)
- Modify: `include/oascpp/schema/validator.hpp` (free `validate`/`evaluate` take `const ValidationOptions&`)
- Modify: `src/schema/detail/validation_run.hpp` (`const ValidationOptions& options_`, `SmallVector<..., 32>` for `active_`, `schema_stack_`, `dynamic_scope_`, `instance_tokens_`)
- Modify: `src/schema/validator.cpp` (free `validate`/`evaluate` construct `ValidationRun` directly without copying `ValidationOptions`)
- Modify: `src/schema/schema.cpp` (update `Schema::validate`/`evaluate` if needed)

- [ ] **Step 1:** Implement `include/oascpp/detail/small_vector.hpp` (`push_back`, `pop_back`, `back`, `empty`, `size`, `operator[]`, `begin`/`end` contiguous or clean iteration, copy/assign, automatic spillover from `std::array<T, N>` to `std::vector<T>`).
- [ ] **Step 2:** Wire `SmallVector<..., 32>` into `DecodeContext::tokens` and `ValidationRun::{active_, schema_stack_, dynamic_scope_, instance_tokens_}`.
- [ ] **Step 3:** Switch `ValidationRun::options_` to `const ValidationOptions&` and update free `schema::validate`/`evaluate` to take `const ValidationOptions&` and call `ValidationRun` directly.
- [ ] **Step 4:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 2: Compile-Time Sorted `properties` + Binary Search in `ValidationRun::find_property`

**Files:**
- Modify: `src/schema/detail/compiler_storage.cpp` (sort `properties` `MemberEntry` entries lexicographically by key in `compile_member_map` when `std::string_view(keyword) == "properties"`)
- Modify: `src/schema/detail/validator_helpers.cpp` (`find_property`: linear scan for `count <= 8`, binary search for `count > 8`)
- Modify: `tests/test_schema.cpp` (add test for 32-property object validating matching, missing, and invalid properties across first/middle/last keys)

- [ ] **Step 1:** Sort `entries` by `schema_.key(lhs) < schema_.key(rhs)` in `compile_member_map` when `std::string_view(keyword) == "properties"`.
- [ ] **Step 2:** Implement binary search for `run.count > 8` in `ValidationRun::find_property`.
- [ ] **Step 3:** Add 32-property test in `tests/test_schema.cpp`, build and run `ctest`. Commit.

---

### Task 3: Zero-Dependency Micro-Benchmark Suite (`benchmarks/`)

**Files:**
- Create: `benchmarks/CMakeLists.txt`
- Create: `benchmarks/bench_validate_decode.cpp`
- Modify: `CMakeLists.txt` (add `option(OASCPP_BUILD_BENCHMARKS "Build oascpp micro-benchmarks" OFF)`)

- [ ] **Step 1:** Implement `benchmarks/bench_validate_decode.cpp` with a thread-local / atomic allocation counter overriding global `operator new` (when benchmarking) and `std::chrono::steady_clock` measuring ns/op and allocs/op across:
  1. Small-object `Validator::validate` (`flag` mode)
  2. 32-property object `Validator::validate` (`flag` mode)
  3. Dynamic `Bindings::decode<T>` vs Static `oascpp::decode<T>`
  4. `openapi::Document::decode_request_body<T>` (dynamic vs static)
- [ ] **Step 2:** Build with `-DOASCPP_BUILD_BENCHMARKS=ON` in release/RelWithDebInfo or default build, run `./build/benchmarks/oascpp_benchmarks`, verify 0 allocs/op on `Validator::validate` and capture actual numbers. Commit.

---

### Task 4: Release `0.9.0`, Docs & ASan/UBSan Verification

**Files:**
- Modify: `CMakeLists.txt` (`VERSION 0.9.0`)
- Modify: `include/oascpp/version.hpp` (`0.9.0`)
- Modify: `README.md`, `CHANGELOG.md`

- [ ] **Step 1:** Bump version to `0.9.0`, document `OASCPP_BUILD_BENCHMARKS` and hot-path optimizations in `README.md` & `CHANGELOG.md`.
- [ ] **Step 2:** Run standard build + CTest and offline ASan + UBSan build + CTest (`rm -rf build-asan`). Verify 0 warnings and 3/3 pass. Commit.
