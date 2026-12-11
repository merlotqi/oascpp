# Zero-Cost Compile-Time Static Bindings Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship `oascpp` `0.8.0` with zero-allocation `DecodeContext` path tracking, zero-cost compile-time `BindingTraits<T>` static decoding (`-fno-rtti` compatible), and `Bindings`-free static `decode_*<T>` overloads on `openapi::Document`.

**Architecture:** Replace eager `ErrorPath` in `DecodeContext` with `LocationToken` (`string_view` / `size_t`) materialized only on error. Add `include/oascpp/binding/static_binding.hpp` using C++17 SFINAE + `if constexpr` + `std::apply` over `constexpr` `StaticField` / `EnumEntry` / `StaticVariantCase` / `VariantDefault` descriptors. Wire `Bindings`-free `decode_*<T>` overloads in `openapi::Document`.

**Tech Stack:** C++17 (no RTTI required for static bindings, zero third-party deps), CMake 3.16+, GoogleTest v1.16.0, ASan/UBSan.

**Design Spec:** `docs/superpowers/specs/2026-12-12-zero-cost-static-binding-design.md`

---

### Task 1: Zero-Allocation `DecodeContext` Path Tracking + `constexpr` Descriptors

**Files:**
- Modify: `include/oascpp/binding/types.hpp` (add `StaticField`, `static_field`, `EnumEntry`, `enum_entry`, `StaticVariantCase`, `static_variant_case`)
- Modify: `include/oascpp/binding/detail/traits.hpp` (add `is_static_variant_case`)
- Modify: `include/oascpp/binding/detail/decode_helpers.hpp` (replace `ErrorPath path` with `std::vector<DecodeLocationToken> tokens` + `push_key`/`push_index`/`pop_back`/`materialize_path`)
- Modify: `include/oascpp/binding/bindings.hpp` (update `context.path.*` calls to `context.push_key`/`push_index`/`pop_back`)

- [ ] **Step 1:** Add `StaticField`, `EnumEntry`, `StaticVariantCase` and their `constexpr` factories to `types.hpp`, and `is_static_variant_case` to `traits.hpp`.
- [ ] **Step 2:** Update `DecodeContext` in `decode_helpers.hpp` to track `std::vector<DecodeLocationToken>` and materialize `ErrorPath` only inside `report()`. Update `bindings.hpp` call sites (`context.path.push_key` -> `context.push_key`, etc., and `trial.tokens = context.tokens`).
- [ ] **Step 3:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 2: Compile-Time Static Binding Engine (`static_binding.hpp`) & `-fno-rtti` Verification

**Files:**
- Create: `include/oascpp/binding/static_binding.hpp`
- Modify: `include/oascpp/binding.hpp` (include `<oascpp/binding/static_binding.hpp>` as well)
- Create: `tests/test_static_binding.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_static_binding.cpp`)

- [ ] **Step 1:** Implement `include/oascpp/binding/static_binding.hpp` with:
  - `template <class T, class Enable = void> struct BindingTraits {};`
  - SFINAE detection traits (`has_static_custom_decode`, `has_static_fields`, `has_static_enum_entries`, `has_static_variant`).
  - `oascpp::decode<T>(ValueView)` and `oascpp::decode<T>(ValueView, const schema::CompiledSchema&, schema::SchemaId, DecodeOptions = {})`.
  - Full zero-RTTI, zero-`std::function`, zero-hash-map static dispatch supporting custom decoders, `std::optional`, primitives, `std::string`, `std::vector`, `std::map`/`std::unordered_map`, enums, discriminated `std::variant` (with `variant_default<Alt>()`), generic `oneOf` `std::variant`, structs (`std::apply` over `fields()`), and Schema `default` fallback.
  - Macros `OASCPP_STATIC_BIND`, `OASCPP_STATIC_ENUM`, `OASCPP_STATIC_VARIANT`.
- [ ] **Step 2:** Create `tests/test_static_binding.cpp` testing all static binding shapes, nested errors with JSON Pointer paths, Schema `default` fallback, and duplicate/unknown/missing discriminator cases.
- [ ] **Step 3:** Verify `include/oascpp/binding/static_binding.hpp` compiles cleanly under `-std=c++17 -fno-rtti -Wall -Wextra -Wpedantic -Werror`.
- [ ] **Step 4:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 3: `openapi::Document` Static `decode_*<T>` Overloads

**Files:**
- Modify: `include/oascpp/openapi/document.hpp` (add `Bindings`-free static overloads for `decode_schema`, `decode_request_body` x2, `decode_response_body` x2, `decode_request_item` x2, `decode_response_item` x2)
- Modify: `tests/test_static_binding.cpp` (add end-to-end `openapi::Document` static decode tests for schema, request body, response body, and streaming items)

- [ ] **Step 1:** Add private `static_decode_with_target<T>` and all 9 `Bindings`-free `decode_*<T>` overloads to `include/oascpp/openapi/document.hpp` (preserving default `AccessMode::request` / `response`).
- [ ] **Step 2:** Add end-to-end tests in `tests/test_static_binding.cpp` exercising `api.decode_schema<T>`, `api.decode_request_body<T>`, `api.decode_response_body<T>`, `api.decode_request_item<T>`, `api.decode_response_item<T>` with zero `Bindings` object.
- [ ] **Step 3:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 4: Release `0.8.0`, Docs & ASan/UBSan Verification

**Files:**
- Modify: `CMakeLists.txt` (`VERSION 0.8.0`)
- Modify: `include/oascpp/version.hpp` (`0.8.0`)
- Modify: `README.md`, `CHANGELOG.md`

- [ ] **Step 1:** Bump version to `0.8.0` and document zero-cost static bindings (`OASCPP_STATIC_BIND`, `OASCPP_STATIC_ENUM`, `OASCPP_STATIC_VARIANT`, `BindingTraits<T>`, `oascpp::decode<T>`, and `Bindings`-free `openapi::Document::decode_*<T>`).
- [ ] **Step 2:** Run standard build + CTest and offline ASan + UBSan build + CTest (`rm -rf build-asan` afterward). Verify 0 warnings and 3/3 pass. Commit.
