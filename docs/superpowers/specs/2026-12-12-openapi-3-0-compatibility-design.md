# OpenAPI 3.0 Compatibility (`openapi30` Schema Dialect & 3.0 Document Compiler) — Design Spec

**Date:** 2026-12-12  
**Status:** Ready for Review  
**Target Version:** `oascpp` 0.6.0  
**Builds on:** `docs/superpowers/specs/2026-12-11-openapi-ast-yaml-and-binding-pipeline-design.md` (implemented in `0.5.0`)

---

## 1. Purpose and Scope

Add full **OpenAPI 3.0** (`3.0.x`) support to `oascpp` alongside OpenAPI 3.1 so callers can parse OpenAPI 3.0 JSON/YAML specifications, validate JSON payloads with strict OpenAPI 3.0 Schema Object semantics, and decode validated payloads directly into C++ structs through the same `openapi::Document` and `Bindings` pipeline.

### In Scope
1. **Strict `Dialect::openapi30` Schema dialect**:
   - Enable `profile_for(Dialect::openapi30)` (`supported = true`), `default_vocabularies(Dialect::openapi30)`, and built-in OAS extension vocabulary activation (`discriminator`, `xml`, `externalDocs`, `example`).
   - Support `nullable: true`, boolean `exclusiveMinimum` / `exclusiveMaximum`, single-string `type` (rejecting `"null"` and type arrays), and `$ref` sibling suppression (`ref_siblings_apply = false`).
   - Strictly reject OpenAPI 3.1 / JSON Schema 2020-12-only keywords (`const`, `prefixItems`, `contains`/`minContains`/`maxContains`, `if`/`then`/`else`, `dependentRequired`/`dependentSchemas`, `unevaluatedProperties`/`unevaluatedItems`, `$dynamicRef`) with `ErrorCode::schema_invalid`.
2. **Direction-aware `required` relaxation for `readOnly` / `writeOnly`** (applies uniformly to both OpenAPI 3.0 and OpenAPI 3.1):
   - In `AccessMode::request`, missing `required` properties whose declared property schema (following `$ref`) has `readOnly: true` do not trigger `object_required`.
   - In `AccessMode::response`, missing `required` properties whose declared property schema (following `$ref`) has `writeOnly: true` do not trigger `object_required`.
3. **Strict OpenAPI 3.0 document compiler**:
   - Accept `openapi: "3.0.<digits>"` (with optional `-`/`+` suffix) alongside `"3.1.<digits>"`, exposing `openapi::SpecVersion` (`openapi_3_0`, `openapi_3_1`) via `Document::spec_version()`.
   - Require `paths` in 3.0 documents (`ErrorCode::missing_field` if absent).
   - Reject 3.1-only fields (`jsonSchemaDialect`, `webhooks`, `components.pathItems`) in 3.0 documents with `ErrorCode::unexpected_field`.
   - Pass `default_dialect = Dialect::openapi30` into `SchemaCompileSession` for 3.0 documents.
4. **Tests, docs, and `0.6.0` release**:
   - Dedicated `tests/test_schema_openapi30.cpp` and expanded `tests/test_openapi_document.cpp`.
   - Zero compiler warnings, 100% passing unit tests, examples, and ASan + UBSan verification.

### Out of Scope
- Swagger 2.0, JSON Schema Draft 4 / Draft 7 / 2019-09 standalone conformance suites.
- OpenAPI 3.0 `nullable: true` bypassing explicit `enum` values that do not include `null` (per OAS 3.0.3 errata, `nullable` widens `type` only).

---

## 2. Detailed Design

### 2.1 `Dialect::openapi30` Profile (`include/oascpp/schema/dialect.hpp`)

Add `bool allows_null_type = true;` to `DialectProfile` and update `profile_for(Dialect::openapi30)`:

```cpp
case Dialect::openapi30:
  profile.supported = true;
  profile.allows_nullable = true;
  profile.allows_null_type = false;
  profile.ref_siblings_apply = false;
  profile.exclusive_is_boolean = true;
  profile.type_may_be_array = false;
  profile.has_prefix_items = false;
  profile.has_if_then_else = false;
  profile.has_contains = false;
  profile.has_const = false;
  profile.has_dependent_keywords = false;
  profile.has_unevaluated = false;
  profile.has_dynamic_ref = false;
  profile.defs_keyword = "definitions";
  break;
```

Update `default_vocabularies(Dialect)`:

```cpp
case Dialect::openapi30:
  return vocab_core | vocab_applicator | vocab_validation | vocab_meta_data | vocab_format_annotation;
```

In `src/schema/detail/compiler_dialect.cpp`:
- Activate the built-in OAS base extension vocabulary (`discriminator`, `xml`, `externalDocs`, `example`) for both `Dialect::openapi31` and `Dialect::openapi30`.

### 2.2 Strict `openapi30` Keyword Compilation (`src/schema/compiler.cpp` & `src/schema/detail/compiler_keyword_*.cpp`)

1. **`$ref` sibling suppression (`!active_profile().ref_siblings_apply`)**:
   - In `SchemaCompiler::fill_node`: read `$ref` first; if `has_keyword(node.present, Keyword::ref) && !active_profile().ref_siblings_apply`, return immediately after `read_refs` so sibling keywords (including sibling `nullable` or metadata) neither apply nor cause spurious errors.
2. **`$dynamicRef`**:
   - In `read_refs`: if `$dynamicRef` is present and `!active_profile().has_dynamic_ref`, fail with `ErrorCode::schema_invalid` (`"$dynamicRef is not supported by this dialect"`).
3. **`type` and `nullable`**:
   - In `read_type`:
     - If `type` is `"null"` and `!active_profile().allows_null_type`, fail with `ErrorCode::schema_invalid` (`"type 'null' is not supported by this dialect; use nullable: true"`).
     - `type` arrays already fail when `!active_profile().type_may_be_array`.
     - If `nullable` is present and `active_profile().allows_nullable`:
       - Require `nullable.is_boolean()` (else fail with `ErrorCode::schema_invalid`).
       - If `nullable.as_boolean() && node.types != 0`, set `node.types |= type_bit_null`.
4. **Strict rejection of unsupported 2020-12 keywords**:
   - `compiler_keyword_string_array.cpp`:
     - `prefixItems` with `!has_prefix_items` -> `schema_invalid` (already present).
     - `contains` / `minContains` / `maxContains` with `!has_contains` -> `schema_invalid`.
     - `unevaluatedItems` with `!has_unevaluated` -> `schema_invalid`.
   - `compiler_keyword_object_composition.cpp`:
     - `dependentRequired` / `dependentSchemas` with `!has_dependent_keywords` -> `schema_invalid`.
     - `unevaluatedProperties` with `!has_unevaluated` -> `schema_invalid`.
     - `if` / `then` / `else` with `!has_if_then_else` -> `schema_invalid`.
     - `const` with `!has_const` -> `schema_invalid`.

### 2.3 Direction-Aware `required` Relaxation (`src/schema/detail/validator_object.cpp`)

Applies to both `openapi30` and `openapi31` (and `draft2020_12`) whenever `options_.access_mode != AccessMode::none`:

- Add helper `ValidationRun::property_has_access_flag(const SchemaNode& node, std::string_view prop_name, std::string_view access_keyword) const noexcept`:
  - If `!has_keyword(node.present, Keyword::properties)`, return `false`.
  - Look up `SchemaId prop_id = find_property(node.properties, prop_name)`.
  - Follow `ref` chain (bounded by `kMaxRefHops = 32`, guarding `schema_.contains(id)`): if `schema_.keyword_value(id, access_keyword)` is boolean `true`, return `true`.
  - Return `false`.
- In `ValidationRun::check_object` (`required` loop):
  - When `!instance.contains(name)`:
    - If `options_.access_mode == AccessMode::request && property_has_access_flag(node, name, "readOnly")`, `continue;` (do not emit `object_required`).
    - If `options_.access_mode == AccessMode::response && property_has_access_flag(node, name, "writeOnly")`, `continue;` (do not emit `object_required`).
    - Otherwise emit `ErrorCode::object_required` as before.

### 2.4 OpenAPI 3.0 Document Compiler (`include/oascpp/openapi/document.hpp`, `src/openapi/compiler.cpp`, `src/openapi/detail/compiler_state.hpp`)

- Add to `namespace oascpp::openapi`:
  ```cpp
  enum class SpecVersion : std::uint8_t {
    openapi_3_0 = 0,
    openapi_3_1 = 1,
  };
  ```
- Add `[[nodiscard]] SpecVersion spec_version() const noexcept;` to `openapi::Document` (backed by `SpecVersion spec_version_ = SpecVersion::openapi_3_1;`).
- In `src/openapi/compiler.cpp`:
  - Replace `is_valid_openapi_31_version` with `parse_openapi_version(std::string_view version, SpecVersion& out_version)`:
    - `3.0.<digits>` (with optional `-`/`+` suffix) -> `SpecVersion::openapi_3_0`.
    - `3.1.<digits>` (with optional `-`/`+` suffix) -> `SpecVersion::openapi_3_1`.
    - `2.*` or other major/minor -> `ErrorCode::unsupported_dialect`.
    - Malformed patch (e.g. `"3.0."`, `"3.0.abc"`) -> `ErrorCode::invalid_value`.
  - For `SpecVersion::openapi_3_0`:
    - `paths` MUST be present and an object (missing -> `ErrorCode::missing_field`, non-object -> `ErrorCode::invalid_type`).
    - If root contains `jsonSchemaDialect` or `webhooks`, fail with `ErrorCode::unexpected_field`.
    - If `components` contains `pathItems`, fail with `ErrorCode::unexpected_field`.
    - Set `SchemaCompileSession` `default_dialect = schema::Dialect::openapi30`.
  - For `SpecVersion::openapi_3_1`:
    - Keep existing rules unchanged (`paths` or `components` or `webhooks` required, `jsonSchemaDialect` supported, `default_dialect = schema::Dialect::openapi31`).

---

## 3. Testing & Acceptance Criteria

### New & Expanded Tests
- `tests/test_schema_openapi30.cpp`:
  - `nullable: true` with `string`/`integer`/`object`, `nullable: false`, non-boolean `nullable` rejected (`schema_invalid`).
  - Boolean `exclusiveMinimum: true` / `exclusiveMaximum: true` (with and without `minimum`/`maximum`), numeric `exclusiveMinimum` rejected (`schema_invalid`).
  - `$ref` ignores sibling keywords (including sibling `nullable: true` and sibling `minimum`).
  - Strict rejections: `type: ["string", "null"]`, `type: "null"`, `const`, `prefixItems`, `contains`/`minContains`/`maxContains`, `if`/`then`/`else`, `dependentRequired`/`dependentSchemas`, `unevaluatedProperties`/`unevaluatedItems`, `$dynamicRef`.
  - Built-in OAS extension keywords (`discriminator`, `xml`, `externalDocs`, `example`) captured on `openapi30` nodes.
  - Direction-aware `required` relaxation: single `Pet` schema with `required: ["id", "name", "secret"]`, `id: {readOnly: true}`, `secret: {writeOnly: true}` validates requests without `id` and responses without `secret`, while still rejecting `id` in requests and `secret` in responses and still requiring `name` in both.
- `tests/test_openapi_document.cpp`:
  - Full OpenAPI 3.0.3 document compilation (`spec_version() == SpecVersion::openapi_3_0`), `validate_request_body`, `validate_response_body`, and one-step `decode_request_body<T>` / `decode_response_body<T>` with `nullable: true` -> `std::optional<T>`, boolean `exclusiveMinimum`, `default` fallback, and `readOnly`/`writeOnly` `required` relaxation.
  - Strict 3.0 rejections: missing `paths` (`missing_field`), root `webhooks` (`unexpected_field`), root `jsonSchemaDialect` (`unexpected_field`), `components.pathItems` (`unexpected_field`), malformed `"3.0."` (`invalid_value`).

### Acceptance Criteria
1. All `oascpp_tests` and `oascpp_example_*` pass with **0 warnings** under `-Wall -Wextra -Wpedantic` / `/W4`.
2. ASan + UBSan build passes with 0 warnings and 0 errors.
3. Core `liboascpp.a` stays free of `<regex>`, `<iostream>`, `<sstream>`, and third-party dependencies.
4. Version bumped to `0.6.0` with updated `README.md` and `CHANGELOG.md`.
