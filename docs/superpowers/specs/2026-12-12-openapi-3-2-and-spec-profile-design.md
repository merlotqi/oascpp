# OpenAPI 3.2 Support & Data-Driven `SpecProfile` — Design Spec

**Date:** 2026-12-12  
**Status:** Approved  
**Target Version:** `oascpp` 0.7.0  
**Builds on:** `docs/superpowers/specs/2026-12-12-openapi-3-0-compatibility-design.md` (implemented in `0.6.0`)

---

## 1. Purpose and Scope

Add **OpenAPI 3.2** (`3.2.x`) support to `oascpp` and replace scattered `SpecVersion` conditionals in `src/openapi/` with a data-driven `SpecProfile` table (mirroring `schema::DialectProfile`).

### In Scope
1. **Data-driven `SpecProfile`** (`src/openapi/detail/spec_profile.hpp`):
   - Single table describing the exact feature matrix for `SpecVersion::openapi_3_0`, `SpecVersion::openapi_3_1`, and `SpecVersion::openapi_3_2`.
   - All OpenAPI 3.x versions share `src/openapi/`; version checks become semantic profile queries (`profile_.allows_self`, `profile_.allows_item_schema`, etc.).
2. **OpenAPI 3.2 Document & AST features**:
   - `SpecVersion::openapi_3_2` accepting `openapi: "3.2.<digits>"` (optional `-`/`+` suffix).
   - **`$self`**: optional root string URI reference establishing the document's base URI (resolved against `CompileOptions::base_uri` when both are supplied; rejected with `unexpected_field` in 3.0/3.1).
   - **`query` HTTP method + `additionalOperations`**: `query` recognized as a standard PathItem operation method in 3.2; `additionalOperations` map of custom HTTP method names (ASCII-lowercased in `Operation::method`, rejecting collisions with standard methods or duplicate keys; rejected with `unexpected_field` in 3.0/3.1).
   - **`components.mediaTypes` + MediaType `$ref`**: `parse_content` resolves `$ref` on `MediaType` objects in 3.2 (rejected with `unexpected_field` in 3.0/3.1).
   - **`MediaType::itemSchema`**: optional `schema::SchemaId item_schema = schema::no_schema;` on `openapi::MediaType` (for `application/jsonl`, `application/json-seq`, `text/event-stream`, etc.; rejected with `unexpected_field` in 3.0/3.1).
   - **Item-level validate & decode APIs** on `openapi::Document`:
     - `validate_request_item` (by `operation_id` and by `(method, path_template)`)
     - `validate_response_item` (by `operation_id` and by `(method, path_template)`)
     - `decode_request_item<T>` (both overloads)
     - `decode_response_item<T>` (both overloads)
     - Same `AccessMode::request` / `AccessMode::response` defaults as `validate_*_body` / `decode_*_body`.
   - **`in: querystring` parameter location**: accepted in 3.2 (including optional `content` map with a single MediaType schema when `schema` is absent), with strict mutual-exclusion check forbidding `in: querystring` and `in: query` parameters on the same `Operation` (`ErrorCode::invalid_value`); rejected in 3.0/3.1.
3. **`Bindings::bind_variant` default fallback (`variant_default<Alt>()`)**:
   - Supports OpenAPI 3.2 `discriminator.defaultMapping` ergonomics: allows registering one optional `VariantDefault<Alt>` case alongside `variant_case<Alt>(tag)` in `bind_variant<Variant>(discriminator_property, ...)`.
   - When the discriminator property is missing or does not match any explicit `tag`, decodes directly into `DefaultAlt` instead of failing with `missing_field` / `enum_mismatch`.
4. **Tests, docs, and `0.7.0` release**:
   - Comprehensive unit tests in `tests/test_openapi_3_2.cpp` and `tests/test_binding.cpp`.
   - Zero warnings under `-Wall -Wextra -Wpedantic`, 100% passing `oascpp_tests`, `oascpp_example_*`, and ASan + UBSan build.

### Out of Scope
- OAuth 2.0 Device Flow, `oauth2MetadataUrl`, URI-based security schemes.
- Hierarchical Tag trees (`Tag::summary`, `parent`, `kind`).
- Multipart / `prefixEncoding` / `itemEncoding` wire codecs.

---

## 2. Detailed Design

### 2.1 `SpecProfile` (`src/openapi/detail/spec_profile.hpp`)

```cpp
struct SpecProfile {
  SpecVersion version = SpecVersion::openapi_3_1;
  schema::Dialect default_schema_dialect = schema::Dialect::openapi31;
  bool paths_required = false;
  bool allows_webhooks = false;
  bool allows_json_schema_dialect = false;
  bool allows_component_path_items = false;
  bool allows_component_media_types = false;
  bool allows_self = false;
  bool allows_query_method = false;
  bool allows_additional_operations = false;
  bool allows_media_type_ref = false;
  bool allows_item_schema = false;
  bool allows_querystring = false;
};
```

| Field | `openapi_3_0` | `openapi_3_1` | `openapi_3_2` |
| --- | :---: | :---: | :---: |
| `default_schema_dialect` | `openapi30` | `openapi31` | `openapi31` |
| `paths_required` | `true` | `false` | `false` |
| `allows_webhooks` | `false` | `true` | `true` |
| `allows_json_schema_dialect` | `false` | `true` | `true` |
| `allows_component_path_items` | `false` | `true` | `true` |
| `allows_component_media_types` | `false` | `false` | `true` |
| `allows_self` | `false` | `false` | `true` |
| `allows_query_method` | `false` | `false` | `true` |
| `allows_additional_operations` | `false` | `false` | `true` |
| `allows_media_type_ref` | `false` | `false` | `true` |
| `allows_item_schema` | `false` | `false` | `true` |
| `allows_querystring` | `false` | `false` | `true` |

### 2.2 `$self` Base URI Resolution
- In `OpenApiCompiler`: if `profile_.allows_self` and root contains `$self`:
  - Must be a non-empty string (else `ErrorCode::invalid_type` / `invalid_value`).
  - Effective base URI = `canonical_uri(resolve_uri(options.base_uri, self_str))`.
  - Applied to both `doc_uris_[0]` / `doc_by_uri_` and `SchemaCompileSession`'s `base_uri` before compiling any schemas or paths.
- If `!profile_.allows_self` and root contains `$self`, fail with `ErrorCode::unexpected_field`.

### 2.3 `query`, `additionalOperations`, `components.mediaTypes`, `itemSchema`, `in: querystring`
- **`query` & `additionalOperations`**:
  - In `compile_path_item`: standard methods include `"query"` when `profile_.allows_query_method`.
  - If `additionalOperations` is present: reject with `unexpected_field` when `!profile_.allows_additional_operations`; require object; each key must be non-empty, ASCII-lowercased, must not collide with any standard method (`get`, `put`, `post`, `delete`, `options`, `head`, `patch`, `trace`, `query`), and must not duplicate another `additionalOperations` method after lowercasing (`ErrorCode::invalid_value`).
- **`components.mediaTypes` & MediaType `$ref`**:
  - If `components.mediaTypes` is present when `!profile_.allows_component_media_types`, fail with `ErrorCode::unexpected_field`.
  - In `parse_content`: if a MediaType entry contains `$ref`, reject with `unexpected_field` when `!profile_.allows_media_type_ref`; otherwise resolve via `resolve_ref_object(...)`.
- **`MediaType::item_schema` & Item Pipeline**:
  - `openapi::MediaType` gains `schema::SchemaId item_schema = schema::no_schema;`.
  - In `parse_content`: if `itemSchema` is present and `!profile_.allows_item_schema`, fail with `ErrorCode::unexpected_field`; otherwise compile via `add_schema_entry(...)`.
  - `openapi::Document` adds `validate_request_item`, `validate_response_item`, `decode_request_item<T>`, `decode_response_item<T>` (both `operation_id` and `(method, path_template)` overloads), resolving `mt->item_schema` (failing with `ErrorCode::schema_invalid` when absent).
- **`in: querystring`**:
  - In `parse_parameter`: if `location == "querystring"` and `!profile_.allows_querystring`, fail with `ErrorCode::invalid_value`.
  - After merging path-level and operation-level parameters on an `Operation`, if the merged list contains both `location == "querystring"` and `location == "query"`, fail with `ErrorCode::invalid_value`.

### 2.4 `Bindings::bind_variant` with `variant_default<Alt>()`
- In `include/oascpp/binding/types.hpp`:
  ```cpp
  template <class Alt>
  struct VariantDefault {
    using type = Alt;
  };

  template <class Alt>
  [[nodiscard]] constexpr VariantDefault<Alt> variant_default() noexcept {
    return {};
  }
  ```
- In `include/oascpp/binding/detail/traits.hpp`:
  - Add `is_variant_case<T>` and `is_variant_default<T>`.
- In `include/oascpp/binding/bindings.hpp` (`bind_variant`):
  - Accept any mix of `VariantCase<Alt>` and at most one `VariantDefault<DefaultAlt>` (`static_assert` at most one `VariantDefault`, all `Alt` types are alternatives of `Variant`).
  - At decode time:
    - If `discriminator_property` is missing or its string value matches no explicit `VariantCase`, and a `VariantDefault<DefaultAlt>` was registered, decode directly into `DefaultAlt` (`emplace<DefaultAlt>`).
    - If `discriminator_property` is present and non-string, still report `ErrorCode::type_mismatch`.
    - When no `VariantDefault` is registered, existing behavior is 100% unchanged.
