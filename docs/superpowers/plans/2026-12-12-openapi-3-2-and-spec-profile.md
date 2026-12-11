# OpenAPI 3.2 Support & Data-Driven `SpecProfile` Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship `oascpp` `0.7.0` with a data-driven `SpecProfile` table for OpenAPI 3.0/3.1/3.2, full OpenAPI 3.2 support (`$self`, `query` + `additionalOperations`, `components.mediaTypes` + MediaType `$ref`, `MediaType::itemSchema` + `decode_*_item<T>`, `in: querystring` mutual exclusion), and `variant_default<Alt>()` in `Bindings::bind_variant`.

**Architecture:** Introduce `src/openapi/detail/spec_profile.hpp` as the single source of truth for OpenAPI 3.0/3.1/3.2 differences (mirroring `schema::DialectProfile`). All 3.x versions continue sharing `src/openapi/` with zero duplicated parsers. Extend `openapi::MediaType` with `item_schema`, `openapi::Document` with item-level validate/decode APIs, and `include/oascpp/binding/` with `VariantDefault<Alt>`.

**Tech Stack:** C++17, zero mandatory third-party deps in `liboascpp.a`, CMake 3.16+, GoogleTest v1.16.0, ASan/UBSan.

**Design Spec:** `docs/superpowers/specs/2026-12-12-openapi-3-2-and-spec-profile-design.md`

---

### Task 1: `SpecVersion::openapi_3_2`, `SpecProfile` Table, and `$self` Base URI

**Files:**
- Create: `src/openapi/detail/spec_profile.hpp`
- Modify: `include/oascpp/openapi/document.hpp` (`SpecVersion::openapi_3_2`)
- Modify: `src/openapi/detail/compiler_state.hpp` (`SpecProfile profile_`, `effective_base_uri_`)
- Modify: `src/openapi/compiler.cpp` (parse `3.2.<digits>`, use `profile_for(spec_version)`, compute `$self` base URI, reject `$self` when `!profile_.allows_self`)
- Create: `tests/test_openapi_3_2.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_openapi_3_2.cpp`)

- [ ] **Step 1:** Create `src/openapi/detail/spec_profile.hpp` with `SpecProfile` and `constexpr SpecProfile profile_for(SpecVersion) noexcept` covering `openapi_3_0`, `openapi_3_1`, `openapi_3_2`.
- [ ] **Step 2:** Add `openapi_3_2 = 2` to `enum class SpecVersion` in `include/oascpp/openapi/document.hpp`.
- [ ] **Step 3:** Update `src/openapi/compiler.cpp` and `compiler_state.hpp` to:
  - Parse `3.2.<digits>` -> `SpecVersion::openapi_3_2` (reject malformed `3.2.` / `3.2.abc` with `invalid_value`).
  - Drive all 3.0/3.1/3.2 document checks (`paths_required`, `allows_webhooks`, `allows_json_schema_dialect`, `allows_component_path_items`, `allows_component_media_types`, `allows_self`) from `profile_`.
  - Compute effective base URI from root `$self` (resolved against `options.base_uri` via `oascpp::detail::canonical_uri(oascpp::detail::resolve_uri(options.base_uri, self_str))`) and pass it to both `doc_uris_[0]`/`doc_by_uri_` and `SchemaCompileSession`'s `base_uri`.
- [ ] **Step 4:** Add `tests/test_openapi_3_2.cpp` testing `3.2.0` / `3.2.1` compilation, `$self` resolving relative external `$ref`s without caller `base_uri`, and rejecting `$self` in 3.0/3.1 with `unexpected_field`.
- [ ] **Step 5:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 2: OpenAPI 3.2 `query`, `additionalOperations`, `components.mediaTypes`, `itemSchema`, and `in: querystring`

**Files:**
- Modify: `include/oascpp/openapi/model.hpp` (add `schema::SchemaId item_schema = schema::no_schema;` to `MediaType`)
- Modify: `src/openapi/detail/compiler_objects.cpp`
- Test: `tests/test_openapi_3_2.cpp`

- [ ] **Step 1:** Add `schema::SchemaId item_schema = schema::no_schema;` to `openapi::MediaType`.
- [ ] **Step 2:** In `src/openapi/detail/compiler_objects.cpp`:
  - Support `"query"` as a standard PathItem method when `profile_.allows_query_method` (in 3.0/3.1, `"query"` is not treated as an operation).
  - Parse `additionalOperations` on PathItem: reject with `unexpected_field` if `!profile_.allows_additional_operations`; require object; ASCII-lowercase method key, reject empty key, standard-method collisions (`get/put/post/delete/options/head/patch/trace/query`), and case-insensitive duplicates with `ErrorCode::invalid_value`.
  - In `parse_content`: if a MediaType entry has `$ref`, reject with `unexpected_field` when `!profile_.allows_media_type_ref`, else resolve via `resolve_ref_object`. If `itemSchema` is present, reject with `unexpected_field` when `!profile_.allows_item_schema`, else compile via `add_schema_entry` into `mt.item_schema`.
  - In `parse_parameter`: if `location == "querystring"`, reject with `ErrorCode::invalid_value` when `!profile_.allows_querystring`; if `schema` is absent and `content` is an object with a media type schema, compile that schema into `param.schema`. After merging path + operation parameters, if both `location == "querystring"` and `location == "query"` exist on the same `Operation`, fail with `ErrorCode::invalid_value`.
- [ ] **Step 3:** Add tests in `tests/test_openapi_3_2.cpp` for `query` method, `additionalOperations` (valid custom method, standard collision, duplicate case-insensitive key, rejected in 3.1), `components.mediaTypes` + `$ref` (valid in 3.2, rejected in 3.1), `itemSchema` (valid in 3.2, rejected in 3.1), `in: querystring` (valid in 3.2, mutual exclusion with `in: query`, rejected in 3.1).
- [ ] **Step 4:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 3: Streaming Item Pipeline (`validate_*_item` & `decode_*_item<T>`)

**Files:**
- Modify: `include/oascpp/openapi/document.hpp`
- Modify: `src/openapi/document.cpp`
- Test: `tests/test_openapi_3_2.cpp`

- [ ] **Step 1:** Add private helpers `resolve_request_item_target` and `resolve_response_item_target` (returning `mt->item_schema`, or `ErrorCode::schema_invalid` when `no_schema`).
- [ ] **Step 2:** Add public methods on `openapi::Document`:
  - `validate_request_item` (by `operation_id` and by `(method, path_template)`)
  - `validate_response_item` (by `operation_id` and by `(method, path_template)`)
  - `decode_request_item<T>` (both overloads)
  - `decode_response_item<T>` (both overloads)
  - Default `AccessMode::request` / `AccessMode::response` when caller leaves `AccessMode::none`.
- [ ] **Step 3:** Add end-to-end tests in `tests/test_openapi_3_2.cpp` validating and decoding `application/jsonl` / `text/event-stream` items into C++ structs (including `readOnly`/`writeOnly` access modes and missing `itemSchema` -> `schema_invalid`).
- [ ] **Step 4:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 4: `Bindings::bind_variant` Default Fallback (`variant_default<Alt>()`)

**Files:**
- Modify: `include/oascpp/binding/types.hpp` (`VariantDefault<Alt>`, `variant_default<Alt>()`)
- Modify: `include/oascpp/binding/detail/traits.hpp` (`is_variant_case`, `is_variant_default`)
- Modify: `include/oascpp/binding/bindings.hpp` (support optional single `VariantDefault` in `bind_variant`)
- Test: `tests/test_binding.cpp`

- [ ] **Step 1:** Add `VariantDefault<Alt>` and `variant_default<Alt>()` in `include/oascpp/binding/types.hpp`.
- [ ] **Step 2:** Add `detail::is_variant_case<T>` and `detail::is_variant_default<T>` in `include/oascpp/binding/detail/traits.hpp`.
- [ ] **Step 3:** Update `Bindings::bind_variant` in `include/oascpp/binding/bindings.hpp`:
  - `static_assert` every arg is either `VariantCase` or `VariantDefault`, at most 1 `VariantDefault`, and every `::type` is an alternative of `Variant`.
  - Duplicate tag check only over `VariantCase` arguments.
  - At decode time: if `disc` is missing or its string tag does not match any `VariantCase`, fall back to `VariantDefault<DefaultAlt>` if present (still reporting `type_mismatch` if `disc` is present and non-string).
- [ ] **Step 4:** Add unit tests in `tests/test_binding.cpp` (missing discriminator -> default branch, unknown discriminator -> default branch, explicit tag -> explicit branch, non-string discriminator -> `type_mismatch`).
- [ ] **Step 5:** Build and run `cmake --build build && ctest --test-dir build --output-on-failure`. Commit.

---

### Task 5: Release `0.7.0`, Docs & ASan/UBSan Verification

**Files:**
- Modify: `CMakeLists.txt` (`VERSION 0.6.0` -> `VERSION 0.7.0`)
- Modify: `include/oascpp/version.hpp` (`0.7.0`)
- Modify: `README.md`, `CHANGELOG.md`

- [ ] **Step 1:** Bump version to `0.7.0` and update `README.md` & `CHANGELOG.md`.
- [ ] **Step 2:** Run standard build + CTest and offline ASan + UBSan build + CTest (`rm -rf build-asan` afterward). Verify 0 warnings and 3/3 suites passing. Commit.
