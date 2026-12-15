# OpenAPI 3.0 Compatibility Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship `oascpp` `0.6.0` with strict `Dialect::openapi30` Schema Object support, direction-aware `required` relaxation for `readOnly`/`writeOnly`, and strict OpenAPI 3.0 (`3.0.x`) document compilation through the existing `openapi::Document` and `Bindings` pipeline.

**Architecture:** Enable the existing `Dialect::openapi30` table entry in `dialect.hpp`, strictly reject unsupported 2020-12 keywords in the keyword readers when the active resource's `DialectProfile` disables them, suppress `$ref` sibling keywords during compilation when `!ref_siblings_apply`, add `property_has_access_flag` in `ValidationRun::check_object` for direction-aware `required` relaxation, and extend `openapi::detail::OpenApiCompiler` with `SpecVersion::openapi_3_0` strict document rules.

**Tech Stack:** C++17 (zero third-party core dependencies; core free of `<regex>`, `<iostream>`, `<sstream>`), CMake 3.16+, GoogleTest v1.16.0, ASan/UBSan (`OASCPP_ENABLE_SANITIZERS`).

**Design Spec:** `docs/superpowers/specs/2026-12-12-openapi-3-0-compatibility-design.md`

---

## File Map

### Created Files
- `tests/test_schema_openapi30.cpp` — comprehensive `openapi30` dialect & direction-aware `required` tests

### Modified Files
- `include/oascpp/schema/dialect.hpp` — add `allows_null_type`, enable `openapi30` profile and `default_vocabularies(openapi30)`
- `src/schema/detail/compiler_dialect.cpp` — activate built-in OAS extension vocabulary for `Dialect::openapi30`
- `src/schema/compiler.cpp` — suppress `$ref` sibling compilation when `!active_profile().ref_siblings_apply`
- `src/schema/detail/compiler_keyword_core.cpp` — reject `$dynamicRef`, `type: "null"`, non-boolean `nullable` in `openapi30`
- `src/schema/detail/compiler_keyword_string_array.cpp` — reject `contains`/`minContains`/`maxContains`/`unevaluatedItems` when disabled by profile
- `src/schema/detail/compiler_keyword_object_composition.cpp` — reject `dependentRequired`/`dependentSchemas`/`unevaluatedProperties`/`if`/`then`/`else`/`const` when disabled by profile
- `src/schema/detail/validation_run.hpp`, `src/schema/detail/validator_object.cpp` — direction-aware `required` relaxation (`property_has_access_flag`)
- `include/oascpp/openapi/document.hpp`, `src/openapi/document.cpp` — `SpecVersion` enum & `Document::spec_version()`
- `src/openapi/compiler.cpp` — parse `3.0.<digits>` & `3.1.<digits>`, strict 3.0 checks (`paths` required; reject `jsonSchemaDialect`, `webhooks`, `components.pathItems`), `default_dialect = Dialect::openapi30`
- `tests/CMakeLists.txt` — add `test_schema_openapi30.cpp`
- `tests/test_openapi_document.cpp` — update line 259 (`"3.0.3"` -> `"2.0"`), add OpenAPI 3.0 compilation/validation/decode/negative tests
- `CMakeLists.txt`, `include/oascpp/version.hpp`, `README.md`, `CHANGELOG.md` — bump to `0.6.0`

---

### Task 1: Enable Strict `Dialect::openapi30` Schema Dialect

**Files:**
- Modify: `include/oascpp/schema/dialect.hpp:75-180`
- Modify: `src/schema/detail/compiler_dialect.cpp:80-88`
- Modify: `src/schema/compiler.cpp` (`fill_node`)
- Modify: `src/schema/detail/compiler_keyword_core.cpp`
- Modify: `src/schema/detail/compiler_keyword_string_array.cpp`
- Modify: `src/schema/detail/compiler_keyword_object_composition.cpp`
- Create: `tests/test_schema_openapi30.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_schema_openapi30.cpp`)

- [ ] **Step 1: Write failing tests in `tests/test_schema_openapi30.cpp`**

Create `tests/test_schema_openapi30.cpp`:

```cpp
#include <gtest/gtest.h>

#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

js::CompileOptions oas30_options() {
  js::CompileOptions opts;
  opts.dialect = js::Dialect::openapi30;
  return opts;
}

TEST(OascppSchemaOpenApi30, nullable_widens_type_and_requires_boolean) {
  const auto s = js::Schema::compile(make_document(Json::object({
      {"type", "string"},
      {"nullable", true},
  })), oas30_options());
  ASSERT_TRUE(s.has_value()) << s.error().message;
  EXPECT_TRUE(s.value().validate(make_document(Json("ok")).root()).ok());
  EXPECT_TRUE(s.value().validate(make_document(Json(nullptr)).root()).ok());
  EXPECT_FALSE(s.value().validate(make_document(Json(42)).root()).ok());

  const auto not_null = js::Schema::compile(make_document(Json::object({
      {"type", "string"},
      {"nullable", false},
  })), oas30_options());
  ASSERT_TRUE(not_null.has_value());
  EXPECT_FALSE(not_null.value().validate(make_document(Json(nullptr)).root()).ok());

  const auto bad_nullable = js::Schema::compile(make_document(Json::object({
      {"type", "string"},
      {"nullable", "yes"},
  })), oas30_options());
  EXPECT_FALSE(bad_nullable.has_value());
  EXPECT_EQ(bad_nullable.error().code, ErrorCode::schema_invalid);
}

TEST(OascppSchemaOpenApi30, supports_boolean_exclusive_bounds_and_rejects_numeric) {
  const auto s = js::Schema::compile(make_document(Json::object({
      {"type", "number"},
      {"minimum", 0},
      {"exclusiveMinimum", true},
      {"maximum", 10},
      {"exclusiveMaximum", true},
  })), oas30_options());
  ASSERT_TRUE(s.has_value()) << s.error().message;
  EXPECT_TRUE(s.value().validate(make_document(Json(5)).root()).ok());
  EXPECT_FALSE(s.value().validate(make_document(Json(0)).root()).ok());
  EXPECT_FALSE(s.value().validate(make_document(Json(10)).root()).ok());

  const auto bad_num = js::Schema::compile(make_document(Json::object({
      {"type", "number"},
      {"exclusiveMinimum", 0},
  })), oas30_options());
  EXPECT_FALSE(bad_num.has_value());
  EXPECT_EQ(bad_num.error().code, ErrorCode::schema_invalid);
}

TEST(OascppSchemaOpenApi30, ref_suppresses_sibling_keywords) {
  const auto s = js::Schema::compile(make_document(Json::object({
      {"definitions", Json::object({
          {"Name", Json::object({{"type", "string"}, {"minLength", 2}})},
      })},
      {"$ref", "#/definitions/Name"},
      {"nullable", true},
      {"maxLength", 1},
  })), oas30_options());
  ASSERT_TRUE(s.has_value()) << s.error().message;
  // Sibling maxLength: 1 and nullable: true must be ignored.
  EXPECT_TRUE(s.value().validate(make_document(Json("alice")).root()).ok());
  EXPECT_FALSE(s.value().validate(make_document(Json(nullptr)).root()).ok());
}

TEST(OascppSchemaOpenApi30, strictly_rejects_3_1_only_keywords_and_type_forms) {
  const Json invalid_schemas[] = {
      Json::object({{"type", Json::array({"string", "null"})}}),
      Json::object({{"type", "null"}}),
      Json::object({{"const", "fixed"}}),
      Json::object({{"prefixItems", Json::array({Json::object({{"type", "string"}})})}}),
      Json::object({{"contains", Json::object({{"type", "integer"}})}}),
      Json::object({{"minContains", 1}}),
      Json::object({{"maxContains", 2}}),
      Json::object({{"if", Json::object({{"type", "string"}})}}),
      Json::object({{"dependentRequired", Json::object({{"a", Json::array({"b"})}})}}),
      Json::object({{"dependentSchemas", Json::object({{"a", Json::object({{"type", "object"}})}})}}),
      Json::object({{"unevaluatedProperties", false}}),
      Json::object({{"unevaluatedItems", false}}),
      Json::object({{"$dynamicRef", "#meta"}}),
  };
  for (const Json& bad : invalid_schemas) {
    const auto res = js::Schema::compile(make_document(bad), oas30_options());
    EXPECT_FALSE(res.has_value());
    if (!res.has_value()) {
      EXPECT_EQ(res.error().code, ErrorCode::schema_invalid);
    }
  }
}

TEST(OascppSchemaOpenApi30, captures_ecma_262_oas_extension_keywords) {
  const auto s = js::Schema::compile(make_document(Json::object({
      {"type", "object"},
      {"discriminator", Json::object({{"propertyName", "kind"}})},
      {"xml", Json::object({{"name", "pet"}})},
      {"externalDocs", Json::object({{"url", "https://example.com"}})},
      {"example", Json::object({{"kind", "dog"}})},
  })), oas30_options());
  ASSERT_TRUE(s.has_value()) << s.error().message;
  EXPECT_TRUE(s.value().compiled().keyword_value(s.value().compiled().root(), "discriminator").is_object());
  EXPECT_TRUE(s.value().compiled().keyword_value(s.value().compiled().root(), "xml").is_object());
  EXPECT_TRUE(s.value().compiled().keyword_value(s.value().compiled().root(), "externalDocs").is_object());
  EXPECT_TRUE(s.value().compiled().keyword_value(s.value().compiled().root(), "example").is_object());
}

}  // namespace
```

Add `test_schema_openapi30.cpp` to `tests/CMakeLists.txt`.

- [ ] **Step 2: Build and run to verify failure**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="OascppSchemaOpenApi30.*"`
Expected: FAIL (`unsupported_dialect`).

- [ ] **Step 3: Implement `Dialect::openapi30` profile and strict keyword checks**

1. `include/oascpp/schema/dialect.hpp`:
   - Add `bool allows_null_type = true;` to `DialectProfile`.
   - In `default_vocabularies(Dialect)`: add `case Dialect::openapi30: return vocab_core | vocab_applicator | vocab_validation | vocab_meta_data | vocab_format_annotation;`.
   - In `profile_for(Dialect::openapi30)`: set `profile.supported = true; profile.allows_nullable = true; profile.allows_null_type = false; profile.ref_siblings_apply = false; profile.exclusive_is_boolean = true; profile.type_may_be_array = false;` (keeping `has_* = false`, `defs_keyword = "definitions"`).
2. `src/schema/detail/compiler_dialect.cpp`:
   - Change `if (dialect == Dialect::openapi31)` to `if (dialect == Dialect::openapi31 || dialect == Dialect::openapi30)` to activate built-in OAS extension vocabulary (`index 0`).
3. `src/schema/compiler.cpp` (`fill_node`):
   - Call `read_refs(node, view);` first; if `failed_` return; if `has_keyword(node.present, Keyword::ref) && !active_profile().ref_siblings_apply`, return immediately (suppressing all sibling keywords).
4. `src/schema/detail/compiler_keyword_core.cpp`:
   - In `read_refs`: when `dynamic_ref.valid()`, if `!active_profile().has_dynamic_ref`, call `fail(ErrorCode::schema_invalid, "$dynamicRef is not supported by this dialect"); return;`.
   - In `read_type`:
     - When `type.is_string()` and `type.as_string() == "null"` and `!active_profile().allows_null_type`, fail `ErrorCode::schema_invalid`.
     - When `nullable.valid() && active_profile().allows_nullable`: if `!nullable.is_boolean()`, fail `ErrorCode::schema_invalid`; if `nullable.as_boolean() && node.types != 0`, `node.types |= type_bit_null;`.
5. `src/schema/detail/compiler_keyword_string_array.cpp`:
   - Reject `minContains` / `maxContains` when `!active_profile().has_contains`, and `unevaluatedItems` when `!active_profile().has_unevaluated`, with `ErrorCode::schema_invalid`.
6. `src/schema/detail/compiler_keyword_object_composition.cpp`:
   - Reject `dependentRequired` / `dependentSchemas` when `!active_profile().has_dependent_keywords`, `unevaluatedProperties` when `!active_profile().has_unevaluated`, `if`/`then`/`else` when `!active_profile().has_if_then_else`, and `const` when `!active_profile().has_const`, with `ErrorCode::schema_invalid`.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: Zero warnings, 3/3 test suites pass (all `OascppSchemaOpenApi30.*` pass).

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/schema/dialect.hpp src/schema/detail/compiler_dialect.cpp src/schema/compiler.cpp src/schema/detail/compiler_keyword_core.cpp src/schema/detail/compiler_keyword_string_array.cpp src/schema/detail/compiler_keyword_object_composition.cpp tests/test_schema_openapi30.cpp tests/CMakeLists.txt
git commit -m "feat(schema): enable strict Dialect::openapi30 profile and keyword rules"
```

---

### Task 2: Direction-Aware `required` Relaxation for `readOnly` / `writeOnly`

**Files:**
- Modify: `src/schema/detail/validation_run.hpp` (declare `property_has_access_flag`)
- Modify: `src/schema/detail/validator_object.cpp:25-40` (implement `property_has_access_flag` and skip matching `required` properties)
- Test: `tests/test_schema_openapi30.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_schema_openapi30.cpp`**

Append to `tests/test_schema_openapi30.cpp`:

```cpp
TEST(OascppSchemaOpenApi30, required_relaxes_read_only_on_request_and_write_only_on_response) {
  const Json pet_schema = Json::object({
      {"type", "object"},
      {"definitions", Json::object({
          {"ReadOnlyId", Json::object({{"type", "integer"}, {"readOnly", true}})},
      })},
      {"properties", Json::object({
          {"id", Json::object({{"$ref", "#/definitions/ReadOnlyId"}})},
          {"name", Json::object({{"type", "string"}})},
          {"secret", Json::object({{"type", "string"}, {"writeOnly", true}})},
      })},
      {"required", Json::array({"id", "name", "secret"})},
  });

  for (js::Dialect dialect : {js::Dialect::openapi30, js::Dialect::openapi31}) {
    js::CompileOptions copts;
    copts.dialect = dialect;
    const auto s = js::Schema::compile(make_document(pet_schema), copts);
    ASSERT_TRUE(s.has_value()) << s.error().message;

    // Request: `id` (readOnly) may be omitted, `name` and `secret` still required, sending `id` is still rejected.
    js::ValidationOptions req;
    req.access_mode = js::AccessMode::request;
    EXPECT_TRUE(s.value().validate(make_document(Json::object({{"name", "Milo"}, {"secret", "pw"}})).root(), req).ok());
    EXPECT_EQ(s.value().validate(make_document(Json::object({{"secret", "pw"}})).root(), req).first_error_code(),
              ErrorCode::object_required);
    EXPECT_EQ(s.value().validate(make_document(Json::object({{"id", 1}, {"name", "Milo"}, {"secret", "pw"}})).root(), req)
                  .first_error_code(),
              ErrorCode::object_read_only_property);

    // Response: `secret` (writeOnly) may be omitted, `id` and `name` still required, sending `secret` is still rejected.
    js::ValidationOptions resp;
    resp.access_mode = js::AccessMode::response;
    EXPECT_TRUE(s.value().validate(make_document(Json::object({{"id", 1}, {"name", "Milo"}})).root(), resp).ok());
    EXPECT_EQ(s.value().validate(make_document(Json::object({{"name", "Milo"}})).root(), resp).first_error_code(),
              ErrorCode::object_required);
    EXPECT_EQ(s.value().validate(make_document(Json::object({{"id", 1}, {"name", "Milo"}, {"secret", "pw"}})).root(), resp)
                  .first_error_code(),
              ErrorCode::object_write_only_property);

    // AccessMode::none: all three are strictly required.
    EXPECT_EQ(s.value().validate(make_document(Json::object({{"name", "Milo"}, {"secret", "pw"}})).root())
                  .first_error_code(),
              ErrorCode::object_required);
  }
}
```

- [ ] **Step 2: Build and run to verify failure**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="OascppSchemaOpenApi30.required_relaxes*"`
Expected: FAIL (`object_required` emitted for `id` in request and `secret` in response).

- [ ] **Step 3: Implement `property_has_access_flag` in `validation_run.hpp` and `validator_object.cpp`**

In `src/schema/detail/validation_run.hpp`, add:
```cpp
[[nodiscard]] bool property_has_access_flag(const SchemaNode& node, std::string_view prop_name,
                                            std::string_view access_keyword) const noexcept;
```

In `src/schema/detail/validator_object.cpp`:
```cpp
bool ValidationRun::property_has_access_flag(const SchemaNode& node, std::string_view prop_name,
                                             std::string_view access_keyword) const noexcept {
  if (!has_keyword(node.present, Keyword::properties)) {
    return false;
  }
  SchemaId id = find_property(node.properties, prop_name);
  constexpr std::size_t kMaxRefHops = 32;
  for (std::size_t hop = 0; hop < kMaxRefHops && schema_.contains(id); ++hop) {
    const ValueView flag = schema_.keyword_value(id, access_keyword);
    if (flag.valid() && flag.is_boolean() && flag.as_boolean()) {
      return true;
    }
    const SchemaNode& prop_node = schema_.node(id);
    if (prop_node.ref == no_schema) {
      break;
    }
    id = prop_node.ref;
  }
  return false;
}
```

In `ValidationRun::check_object` inside the `required` loop (`if (!instance.contains(name))`):
```cpp
if (options_.access_mode == AccessMode::request && property_has_access_flag(node, name, "readOnly")) {
  continue;
}
if (options_.access_mode == AccessMode::response && property_has_access_flag(node, name, "writeOnly")) {
  continue;
}
```

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: Zero warnings, 3/3 test suites pass.

- [ ] **Step 5: Commit**

```bash
git add src/schema/detail/validation_run.hpp src/schema/detail/validator_object.cpp tests/test_schema_openapi30.cpp
git commit -m "feat(schema): relax required for readOnly in requests and writeOnly in responses"
```

---

### Task 3: Strict OpenAPI 3.0 Document Compiler (`SpecVersion::openapi_3_0`)

**Files:**
- Modify: `include/oascpp/openapi/document.hpp` (add `SpecVersion`, `Document::spec_version()`, `spec_version_` member)
- Modify: `src/openapi/document.cpp` (implement `Document::spec_version()`)
- Modify: `src/openapi/compiler.cpp` (parse `3.0.<digits>` and `3.1.<digits>`, strict 3.0 validation, `default_dialect = Dialect::openapi30`)
- Modify: `tests/test_openapi_document.cpp` (update line 259 `"3.0.3"` -> `"2.0"`, add OpenAPI 3.0 end-to-end & negative tests)

- [ ] **Step 1: Update line 259 and add failing OpenAPI 3.0 tests in `tests/test_openapi_document.cpp`**

1. At line 259 of `tests/test_openapi_document.cpp`, update the rejected unsupported version fixture from `"3.0.3"` to `"2.0"` (Swagger 2.0 still unsupported).
2. Append OpenAPI 3.0 tests to `tests/test_openapi_document.cpp`:
   - `compiles_openapi_3_0_document_and_validates_decodes_with_nullable_and_access_modes`:
     - Compiles a full OpenAPI `3.0.3` spec with `paths`, `components.schemas.Pet` (`required: ["id", "name"]`, `id: {type: "integer", readOnly: true}`, `name: {type: "string"}`, `nickname: {type: "string", nullable: true}`, `weight: {type: "number", minimum: 0, exclusiveMinimum: true}`), `post /pets` (`createPet`).
     - Asserts `api.spec_version() == oas::SpecVersion::openapi_3_0` and `api.openapi_version() == "3.0.3"`.
     - `decode_request_body<Pet30>("createPet", "application/json", ...)` succeeds when `id` is omitted, `nickname` is `null` -> `std::nullopt`, `weight` is `4.5`; fails when `weight` is `0` (`numeric_exclusive_minimum`) or `id` is sent (`object_read_only_property`).
     - `decode_response_body<Pet30>("createPet", 201, "application/json", ...)` succeeds with `id: 7`, `name: "Milo"`, `nickname: null`.
   - `strictly_rejects_invalid_openapi_3_0_documents`:
     - Missing `paths` -> `ErrorCode::missing_field`.
     - Root `webhooks` -> `ErrorCode::unexpected_field`.
     - Root `jsonSchemaDialect` -> `ErrorCode::unexpected_field`.
     - `components.pathItems` -> `ErrorCode::unexpected_field`.
     - Malformed `"3.0."` / `"3.0.x"` -> `ErrorCode::invalid_value`.

- [ ] **Step 2: Build and run to verify failure**

Run: `cmake --build build`
Expected: FAIL (`SpecVersion` and `spec_version()` not defined).

- [ ] **Step 3: Implement `SpecVersion` and strict OpenAPI 3.0 compilation**

1. `include/oascpp/openapi/document.hpp`:
   - Add `enum class SpecVersion : std::uint8_t { openapi_3_0 = 0, openapi_3_1 = 1 };`.
   - Add `[[nodiscard]] SpecVersion spec_version() const noexcept;` on `Document`, and `SpecVersion spec_version_ = SpecVersion::openapi_3_1;`.
2. `src/openapi/document.cpp`:
   - Implement `SpecVersion Document::spec_version() const noexcept { return spec_version_; }`.
3. `src/openapi/compiler.cpp`:
   - Replace `is_valid_openapi_31_version` with `parse_openapi_version(std::string_view version, SpecVersion& out_version, Error& out_error)`:
     - Check `"3.0."` -> validate patch digits (same rules as 3.1) -> `SpecVersion::openapi_3_0`.
     - Check `"3.1."` -> validate patch digits -> `SpecVersion::openapi_3_1`.
     - Otherwise -> `ErrorCode::unsupported_dialect` (`"OpenAPI 3.0 or 3.1 is required; found: ..."`).
   - Set `doc_.spec_version_ = spec_version;`.
   - When `spec_version == SpecVersion::openapi_3_0`:
     - Reject root `jsonSchemaDialect` (`ErrorCode::unexpected_field`, `"jsonSchemaDialect is not supported in OpenAPI 3.0"`).
     - Reject root `webhooks` (`ErrorCode::unexpected_field`, `"webhooks is not supported in OpenAPI 3.0"`).
     - Require root `paths` (`ErrorCode::missing_field`, `"OpenAPI 3.0 document requires paths"`).
     - If `components` is an object and contains `pathItems`, reject with `ErrorCode::unexpected_field` (`"components.pathItems is not supported in OpenAPI 3.0"`).
     - Pass `schema::Dialect::openapi30` as `default_dialect` into `make_schema_compile_options`.
   - When `spec_version == SpecVersion::openapi_3_1`:
     - Keep existing 3.1 logic unchanged (`detect_default_dialect` -> `openapi31` / `draft2020_12`).

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: Zero warnings, 3/3 test suites pass.

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/openapi/document.hpp src/openapi/document.cpp src/openapi/compiler.cpp tests/test_openapi_document.cpp
git commit -m "feat(openapi): support strict OpenAPI 3.0 document compilation"
```

---

### Task 4: Release `0.6.0`, Docs & ASan/UBSan Verification

**Files:**
- Modify: `CMakeLists.txt` (`VERSION 0.5.0` -> `VERSION 0.6.0`)
- Modify: `include/oascpp/version.hpp` (`0.6.0`)
- Modify: `README.md` (document OpenAPI 3.0 support, `Dialect::openapi30`, `SpecVersion`, and direction-aware `required` relaxation)
- Modify: `CHANGELOG.md` (add `## [0.6.0] - 2026-12-12`)

- [ ] **Step 1: Bump version to `0.6.0` and update `README.md` and `CHANGELOG.md`**

- [ ] **Step 2: Run standard build & CTest**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: Zero warnings, 3/3 test suites pass.

- [ ] **Step 3: Run ASan + UBSan build offline (reusing `build/_deps/*-src`)**

Run:
```bash
cmake -S . -B build-asan -G Ninja -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_EXAMPLES=ON -DOASCPP_ENABLE_WARNINGS=ON -DOASCPP_ENABLE_SANITIZERS=ON -DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/Users/merlot/codes/oascpp/build/_deps/googletest-src -DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=/Users/merlot/codes/oascpp/build/_deps/nlohmann_json-src
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
rm -rf build-asan
```
Expected: Zero warnings, 3/3 test suites pass, zero sanitizer errors.

- [ ] **Step 4: Commit**

```bash
git add CMakeLists.txt include/oascpp/version.hpp README.md CHANGELOG.md
git commit -m "chore: bump version to 0.6.0 and document OpenAPI 3.0 compatibility"
```
