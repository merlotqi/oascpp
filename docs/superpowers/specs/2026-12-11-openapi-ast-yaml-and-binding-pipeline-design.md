# OpenAPI 3.1 Semantic Model (AST), YAML Adapter, and Full Binding Pipeline — Design Spec

**Date:** 2026-12-11  
**Status:** Ready for Review  
**Target Version:** `oascpp` 0.5.0  
**Supersedes:** Section 6 (Locked Decisions C1–C15) of `docs/superpowers/specs/2026-12-11-schema-foundations-for-api-backends-design.md` (the project scope is intentionally narrowed from a general HTTP gateway/multi-spec runtime to a focused OpenAPI-driven validation and C++ binding library).

---

## 1. Mission and Scope

`oascpp` is a pre-public C++17 static library focused on three core capabilities:

1. **Read OpenAPI specifications** in both **JSON** and **YAML** into a validated, immutable **OpenAPI Semantic Model (AST)** backed by a single shared compiled JSON Schema graph.
2. **Validate caller-provided JSON data** against any target in that OpenAPI document (named component schema, operation request body, or operation response body), returning detailed, structured diagnostics with RFC 6901 JSON Pointer paths.
3. **Decode validated JSON directly into user-registered C++ structs** (including nested structs, containers, dictionaries, enums, custom domain types, discriminated `std::variant` unions, and Schema `default` value fallback) in a single call.

Because the library is pre-public, clean API design takes priority over preserving legacy pre-alpha signatures.

### In Scope (Deliverables P1–P4)

| ID | Deliverable | Purpose |
| --- | --- | --- |
| P1 | Optional `yaml-cpp` adapter (`include/oascpp/adapters/yaml_cpp.hpp`) | Parse YAML OpenAPI specs and data into `ParsedDocument` with zero core dependency. |
| P2 | OpenAPI 3.1 Semantic Model / AST (`include/oascpp/openapi/`) | Parse, validate, resolve OpenAPI `$ref`s, and compile all schemas into one immutable `openapi::Document`. |
| P3 | Full-featured `Bindings` (`include/oascpp/binding.hpp`) | Add `std::map` / `std::unordered_map`, `enum` mapping, custom decoders, `std::variant` (`discriminator` + `oneOf`), and Schema `default` fallback. |
| P4 | One-step Validate-and-Decode Pipeline + End-to-End Examples | Unified `openapi::Document` validation & decoding APIs (`decode_schema`, `decode_request_body`, `decode_response_body`) and updated examples. |

### Explicitly Out of Scope

- HTTP server routing engines, path-template matching/decoding, and query/header/cookie parameter serialization.
- OAuth / security scheme evaluation, callbacks, links, and webhook dispatch.
- Multipart, form-urlencoded, and XML wire codecs.
- Swagger 2.0 and AsyncAPI backends.
- OpenAPI 3.0 document & schema dialect support (deferred to the next incremental phase after 3.1 lands).

---

## 2. Architectural Principles

1. **Zero mandatory third-party dependencies in `liboascpp.a`.** JSON (`nlohmann/json`) and YAML (`yaml-cpp`) remain opt-in self-detecting header adapters via `__has_include`. Core stays free of `<regex>`, `<iostream>`, `<sstream>`, and I/O.
2. **Immutable compiled semantic model.** `openapi::Document` owns all source `ParsedDocument`s, one shared `schema::CompiledSchema` (built via `schema::SchemaCompileSession`), and flat, read-only semantic tables. Once compiled, it is safe to share across threads for concurrent validation and decoding.
3. **No exceptions on hot paths.** Compilation, validation, and decoding report errors through `Result<T>`, `ValidationResult`, and `DecodeResult<T>`.
4. **Source provenance everywhere.** Every OpenAPI semantic node retains its `schema::DocumentRef source` so callers can inspect `x-` vendor extensions as zero-copy `ValueView`s and diagnostics can report exact locations.
5. **Clean API over legacy baggage.** Deprecated pre-alpha helpers (such as global `CompiledSchema::profile()` / `vocabularies()` where superseded by per-resource APIs, or throwing `Bindings::bind`) may be streamlined where doing so improves clarity and safety.

---

## 3. Detailed Design

### P1. Optional YAML Adapter (`include/oascpp/adapters/yaml_cpp.hpp`)

Follows the exact self-detecting pattern of `include/oascpp/adapters/nlohmann_json.hpp`:

- Guards implementation with `#if defined(__has_include) && __has_include(<yaml-cpp/yaml.h>)`, defining `OASCPP_HAS_YAML_CPP` (`1` or `0`). Compiles to nothing when `yaml-cpp` is absent.
- Public functions in `namespace oascpp::adapters::yaml_cpp`:
  ```cpp
  [[nodiscard]] ParsedDocument parse(std::string_view input, std::size_t max_depth = 128);
  [[nodiscard]] Result<ParsedDocument> try_parse(std::string_view input, std::size_t max_depth = 128) noexcept;
  ```
- **YAML-to-Arena conversion rules (YAML 1.2 Core Schema):**
  - `YAML::NodeType::Null` / `Undefined` -> `builder.make_null()`.
  - `YAML::NodeType::Scalar`:
    - If `node.Tag() == "!"` (quoted scalar in `yaml-cpp`), always emit `builder.make_string(raw)` so `"true"`, `"123"`, `"null"` stay strings.
    - Otherwise, check unquoted scalars in order:
      1. Null literals (`""`, `"null"`, `"Null"`, `"NULL"`, `"~"`) -> `make_null()`.
      2. Booleans (`"true"`, `"True"`, `"TRUE"`, `"false"`, `"False"`, `"FALSE"`) -> `make_boolean(...)`.
      3. Signed / unsigned 64-bit decimal integers (strict full-string parse, no trailing chars, no overflow) -> `make_integer` / `make_unsigned`.
      4. Finite IEEE 754 `double` (strict full-string parse) -> `make_real`.
      5. Fallback -> `make_string`.
  - `YAML::NodeType::Sequence` -> `make_array()` + recursive children.
  - `YAML::NodeType::Map` -> `make_object()`; every key must be a scalar (non-scalar keys fail with `ErrorCode::parse_error`).
  - **Depth guard**: Track recursion depth; exceeding `max_depth` fails with `ErrorCode::parse_error` (defends against YAML alias bombs and cyclic anchors).

---

### P2. OpenAPI 3.1 Semantic Model / AST (`include/oascpp/openapi/`)

New public headers:
- `include/oascpp/openapi/model.hpp` — immutable semantic AST types (`Info`, `MediaType`, `Parameter`, `RequestBody`, `Response`, `Operation`, `PathItem`).
- `include/oascpp/openapi/document.hpp` — `CompileOptions`, `openapi::Document` (owning compiled OpenAPI 3.1 artifact + validation & decode entry points).
- `include/oascpp/openapi/openapi.hpp` — umbrella header (also included by `include/oascpp/oascpp.hpp`).

#### Semantic Model Types (`include/oascpp/openapi/model.hpp`)

```cpp
namespace oascpp::openapi {

struct Info {
  std::string title;
  std::string summary;
  std::string description;
  std::string version;
  schema::DocumentRef source;
};

struct MediaType {
  std::string media_type;
  schema::SchemaId schema = schema::no_schema;
  schema::DocumentRef source;
};

struct Parameter {
  std::string name;
  std::string location;  // "query", "header", "path", "cookie", etc.
  bool required = false;
  bool deprecated = false;
  schema::SchemaId schema = schema::no_schema;
  schema::DocumentRef source;
};

struct RequestBody {
  std::string description;
  bool required = false;
  std::vector<MediaType> content;
  schema::DocumentRef source;

  [[nodiscard]] const MediaType* find_media_type(std::string_view media_type) const noexcept;
};

struct Response {
  std::string status;  // exact ("200"), range ("2XX"), or "default"
  std::string description;
  std::vector<MediaType> content;
  schema::DocumentRef source;

  [[nodiscard]] const MediaType* find_media_type(std::string_view media_type) const noexcept;
};

struct Operation {
  std::string method;         // lowercase HTTP method ("get", "post", ...)
  std::string path_template;  // e.g. "/pets/{petId}"
  std::string operation_id;
  std::string summary;
  std::string description;
  bool deprecated = false;
  std::vector<Parameter> parameters;  // merged path-level + operation-level
  std::optional<RequestBody> request_body;
  std::vector<Response> responses;
  schema::DocumentRef source;

  // Resolves status code with OAS precedence: exact ("200") -> range ("2XX") -> "default".
  [[nodiscard]] const Response* find_response(int status_code) const noexcept;
};

struct PathItem {
  std::string path_template;
  std::string summary;
  std::string description;
  std::vector<std::size_t> operation_indices;
  schema::DocumentRef source;
};

}  // namespace oascpp::openapi
```

#### Compilation & Document Validation (`openapi::Document::compile`)

```cpp
struct CompileOptions {
  const schema::SchemaRegistry* registry = nullptr;
  schema::DocumentLoader document_loader;
  std::string base_uri;
  std::vector<schema::ExtensionVocabulary> extension_vocabularies;
  std::size_t max_schemas = std::size_t{1} << 20;
  std::size_t max_documents = 1024;
  std::size_t max_depth = 256;
};

class Document {
 public:
  Document() = default;

  [[nodiscard]] static Result<Document> compile(ParsedDocument document, CompileOptions options = {});

  [[nodiscard]] bool valid() const noexcept;
  [[nodiscard]] std::string_view openapi_version() const noexcept;
  [[nodiscard]] const Info& info() const noexcept;
  [[nodiscard]] const schema::CompiledSchema& schemas() const noexcept;
  [[nodiscard]] ValueView source_view(schema::DocumentRef ref) const noexcept;

  // Semantic lookups
  [[nodiscard]] schema::SchemaId find_schema(std::string_view name) const noexcept;
  [[nodiscard]] const Operation* find_operation(std::string_view operation_id) const noexcept;
  [[nodiscard]] const Operation* find_operation(std::string_view method,
                                                std::string_view path_template) const noexcept;
  [[nodiscard]] const PathItem* find_path(std::string_view path_template) const noexcept;
  [[nodiscard]] const std::vector<Operation>& operations() const noexcept;
  [[nodiscard]] const std::vector<PathItem>& paths() const noexcept;

  // Validation & Decode APIs (defined in P4)
  ...
};
```

#### Compiler Validation & Reference Resolution Rules
1. **Version check**: Root must be an object with string `openapi`:
   - `3.1.*` -> accepted (default schema dialect = `Dialect::openapi31`, or overridden by root `jsonSchemaDialect` if present).
   - `3.0.*` or `2.*` -> rejected with `ErrorCode::unsupported_dialect` and a clear message stating that OpenAPI 3.1 is required.
   - Missing or malformed `openapi` -> `ErrorCode::missing_field` / `ErrorCode::invalid_value`.
2. **Structural checks**:
   - `info` object with string `title` and string `version` is required.
   - At least one of `paths`, `components`, or `webhooks` must be present (per OpenAPI 3.1 specification).
   - Every key in `paths` must start with `'/'`.
   - `operationId`, when present, must be a non-empty string unique across all operations (duplicate -> `ErrorCode::invalid_value`).
3. **OpenAPI `$ref` resolution** (separate from JSON Schema `$ref` resolution, sharing the same RFC 3986 URI + JSON Pointer mechanics and `SchemaRegistry` / `DocumentLoader`):
   - Supports `$ref` on `PathItem`, `Parameter`, `RequestBody`, and `Response` objects (both local `#/components/...` and external URI references).
   - Detects cycles in OpenAPI object `$ref` chains and fails with `ErrorCode::circular_reference`.
   - Validates that the resolved target has the expected object shape (else `ErrorCode::invalid_type` / `ErrorCode::missing_field`).
4. **Shared `SchemaCompileSession`**:
   - Every `components.schemas.<name>`, every `Parameter::schema`, and every `MediaType::schema` (in `RequestBody` and `Response`) is registered into **one** `schema::SchemaCompileSession` configured with `default_dialect = Dialect::openapi31` (or `jsonSchemaDialect`), `registry`, `document_loader`, and `extension_vocabularies`.
   - All schemas share `$ref` memoization, `$id` resources, and external documents.
   - `MediaType::find_media_type` strips media type parameters (e.g., `"application/json; charset=utf-8"` matches `"application/json"`), comparing type/subtype case-insensitively.

---

### P3. Full-Featured `Bindings` (`include/oascpp/binding.hpp`)

Enhances `oascpp::Bindings` to support complete real-world C++ decoding while remaining header-only and dependency-free:

```cpp
struct DecodeOptions {
  // When a compiled schema is supplied, fill missing object fields from the
  // schema's `default` annotation (if present) before reporting missing_field.
  bool apply_defaults = true;
};
```

#### New Binding Capabilities

1. **Associative containers (`std::map<std::string, V>` and `std::unordered_map<std::string, V>`)**:
   - Automatically detected via `detail::is_bound_map<T>`.
   - Requires a JSON object; decodes each member recursively into `output[key]`, pushing `key` onto `context.path` so diagnostics carry exact JSON Pointers.
   - If a schema context is active, descends into `schema::property_schemas(schema, schema_id, key)` for each entry.

2. **Enum mapping (`bind_enum<E>`)**:
   ```cpp
   template <class E>
   Result<void> bind_enum(std::initializer_list<std::pair<std::string_view, E>> entries);
   ```
   - Supports `enum` and `enum class`.
   - Expects a JSON string matching one of the registered names; otherwise reports `ErrorCode::enum_mismatch` at `context.path`.

3. **Custom type decoders (`bind_custom<T>`)**:
   ```cpp
   template <class T, class Fn>
   Result<void> bind_custom(Fn&& decoder);
   // Fn signature: Result<T>(ValueView input)
   ```
   - Checked **before** built-in struct/primitive dispatch, allowing users to bind `Uuid`, timestamps, decimals, or override decoding for any type.
   - If `Fn` returns an `Error`, `DecodeContext` records it at `context.path` with the returned `ErrorCode` and message.

4. **Polymorphic `std::variant<Ts...>` decoding (`bind_variant<Variant>` + generic `oneOf` fallback)**:
   ```cpp
   template <class Alt>
   struct VariantCase {
     std::string tag;
   };

   template <class Alt>
   [[nodiscard]] VariantCase<Alt> variant_case(std::string_view tag);

   template <class Variant, class... Cases>
   Result<void> bind_variant(std::string_view discriminator_property, Cases... cases);
   ```
   - **Discriminator path (when registered via `bind_variant`)**:
     - Expects a JSON object containing string property `discriminator_property`.
     - Looks up the tag value and decodes directly into the matching alternative `Alt` (zero speculative trial errors; exact field-level diagnostics).
     - Missing discriminator property -> `ErrorCode::missing_field`; unknown tag -> `ErrorCode::enum_mismatch`.
   - **Generic `std::variant<Ts...>` fallback (when no discriminator is registered)**:
     - Evaluates each alternative `Alt` in `Ts...` into an isolated temporary `DecodeContext`.
     - If exactly one alternative succeeds, assigns it to `output` and returns `true`.
     - If 0 succeed or >1 succeed (ambiguous), reports `ErrorCode::composition_one_of` at `context.path`.

5. **Schema-aware `default` value fallback**:
   - Add overload:
     ```cpp
     template <class T>
     [[nodiscard]] DecodeResult<T> decode(ValueView input, const schema::CompiledSchema& schema,
                                          schema::SchemaId entry, DecodeOptions options = {}) const;
     ```
   - `DecodeContext` carries optional `const schema::CompiledSchema* schema = nullptr`, `schema::SchemaId current_schema = schema::no_schema`, and `DecodeOptions options`.
   - When `decode_member` looks up `field.name` on the input JSON object and finds it **missing** (`!member_view.valid()`):
     - If `options.apply_defaults && context.schema != nullptr && context.current_schema != schema::no_schema`:
       - Query `schema::property_schemas(*context.schema, context.current_schema, field.name)`.
       - Check each candidate `sub_id` via `context.schema->keyword_value(sub_id, "default")`.
       - If a valid `default` `ValueView` is found, decode from that `ValueView` (so defaults work for primitives, structs, vectors, maps, enums, and optionals alike).
   - When descending into a nested struct member or array element, propagate the candidate `SchemaId` (first property/item schema) so nested defaults also resolve automatically.

6. **Non-throwing registration & decoupled `DecodeResult<T>` factories**:
   - `bind`, `bind_enum`, `bind_custom`, `bind_variant` return `Result<void>` (returning `Error{ErrorCode::invalid_value, "C++ type is already registered"}` on duplicate registration instead of throwing `std::logic_error`). `OASCPP_BIND` stays a clean convenience macro.
   - `DecodeResult<T>` exposes `static DecodeResult<T> from_value(T value)` and `static DecodeResult<T> from_diagnostics(ValidationResult errors)` so `openapi::Document::decode_*` can construct failed results cleanly without friend coupling.

---

### P4. One-Step Validate-and-Decode Pipeline (`openapi::Document`)

Methods on `openapi::Document`:

```cpp
// --- Validation only ---

[[nodiscard]] ValidationResult validate_schema(
    std::string_view schema_name, ValueView instance,
    schema::ValidationOptions options = {}) const;

[[nodiscard]] ValidationResult validate_request_body(
    std::string_view operation_id, std::string_view media_type, ValueView instance,
    schema::ValidationOptions options = {}) const;

[[nodiscard]] ValidationResult validate_request_body(
    std::string_view method, std::string_view path_template, std::string_view media_type,
    ValueView instance, schema::ValidationOptions options = {}) const;

[[nodiscard]] ValidationResult validate_response_body(
    std::string_view operation_id, int status_code, std::string_view media_type,
    ValueView instance, schema::ValidationOptions options = {}) const;

[[nodiscard]] ValidationResult validate_response_body(
    std::string_view method, std::string_view path_template, int status_code,
    std::string_view media_type, ValueView instance,
    schema::ValidationOptions options = {}) const;

// --- Validate + Decode into C++ struct ---

template <class T>
[[nodiscard]] DecodeResult<T> decode_schema(
    std::string_view schema_name, ValueView instance, const Bindings& bindings,
    schema::ValidationOptions validation_options = {},
    DecodeOptions decode_options = {}) const;

template <class T>
[[nodiscard]] DecodeResult<T> decode_request_body(
    std::string_view operation_id, std::string_view media_type, ValueView instance,
    const Bindings& bindings, schema::ValidationOptions validation_options = {},
    DecodeOptions decode_options = {}) const;

template <class T>
[[nodiscard]] DecodeResult<T> decode_request_body(
    std::string_view method, std::string_view path_template, std::string_view media_type,
    ValueView instance, const Bindings& bindings,
    schema::ValidationOptions validation_options = {},
    DecodeOptions decode_options = {}) const;

template <class T>
[[nodiscard]] DecodeResult<T> decode_response_body(
    std::string_view operation_id, int status_code, std::string_view media_type,
    ValueView instance, const Bindings& bindings,
    schema::ValidationOptions validation_options = {},
    DecodeOptions decode_options = {}) const;

template <class T>
[[nodiscard]] DecodeResult<T> decode_response_body(
    std::string_view method, std::string_view path_template, int status_code,
    std::string_view media_type, ValueView instance, const Bindings& bindings,
    schema::ValidationOptions validation_options = {},
    DecodeOptions decode_options = {}) const;
```

#### Pipeline Semantics
- **Default `AccessMode`**:
  - `validate_request_body` / `decode_request_body`: if caller left `options.access_mode == AccessMode::none`, automatically set `AccessMode::request` (rejecting `readOnly` properties).
  - `validate_response_body` / `decode_response_body`: if caller left `options.access_mode == AccessMode::none`, automatically set `AccessMode::response` (rejecting `writeOnly` properties).
- **Lookup failures** (returned in `ValidationResult` / `DecodeResult<T>`, never throwing):
  - Unknown `schema_name` -> `ErrorCode::schema_invalid`
  - Unknown `operation_id` or `(method, path_template)` -> `ErrorCode::route_not_found`
  - Operation has no `requestBody` -> `ErrorCode::request_body_missing`
  - Unmatched `status_code` -> `ErrorCode::response_status_unmatched`
  - Unmatched `media_type` -> `ErrorCode::media_type_unsupported`
- **Two-stage execution in `decode_*<T>`**:
  1. Run `schema::validate(schemas(), target_schema_id, instance, options)`. If `!result.ok()`, return `DecodeResult<T>` containing those exact schema diagnostics (with `instance_path`, `schema_path`, `ErrorCode`, `message`).
  2. Otherwise, call `bindings.decode<T>(instance, schemas(), target_schema_id, decode_options)` and return the result.

---

## 4. File Layout

### New Public Headers
- `include/oascpp/adapters/yaml_cpp.hpp`
- `include/oascpp/openapi/model.hpp`
- `include/oascpp/openapi/document.hpp`
- `include/oascpp/openapi/openapi.hpp`

### New Implementation Files
- `src/openapi/document.cpp` — `openapi::Document` lookups, validation, and `MediaType`/`Response` matching
- `src/openapi/compiler.cpp` — OpenAPI 3.1 AST parser, structural checks, OpenAPI `$ref` resolver, and `SchemaCompileSession` integration

### Modified Files
- `include/oascpp/binding.hpp` — `DecodeOptions`, `map`/`unordered_map`, `bind_enum`, `bind_custom`, `bind_variant` + `oneOf`, schema `default` fallback, non-throwing `Result<void>` registration
- `include/oascpp/oascpp.hpp` — include `<oascpp/openapi/openapi.hpp>`
- `CMakeLists.txt`, `tests/CMakeLists.txt`, `examples/` — build new sources/tests, optional `yaml-cpp` detection, update `examples/user_registration` to use `openapi::Document::decode_request_body`
- `include/oascpp/version.hpp`, `README.md`, `CHANGELOG.md` — bump to `0.5.0`

---

## 5. Testing and Acceptance Criteria

### New Tests
- `tests/test_yaml_cpp.cpp`: YAML 1.2 scalar typing (quoted vs unquoted, null, bool, int64/uint64, double), nested mappings/sequences, anchors/aliases, non-string key rejection, depth-limit bomb protection (compiled when `OASCPP_HAS_YAML_CPP == 1`).
- `tests/test_openapi_document.cpp`: OpenAPI 3.1 compilation, `info`/`paths`/`operations`/`parameters`/`requestBody`/`responses`/`components.schemas`, OpenAPI `$ref` resolution (local & external) + cycle detection, `operationId` uniqueness, `status_code` exact/range/default matching, media-type parameter stripping, OpenAPI 3.0 explicit `unsupported_dialect` rejection, `validate_*` and `decode_*` end-to-end tests.
- `tests/test_binding.cpp` (expanded): `std::map`/`std::unordered_map`, `bind_enum`, `bind_custom`, `bind_variant` (discriminator + missing/unknown tag), generic `std::variant` (`oneOf` match/miss/ambiguity), Schema `default` fallback (top-level & nested, `apply_defaults` on/off), duplicate registration returning `Result<void>` error.

### Acceptance Criteria
1. All `oascpp_tests`, `oascpp_example_*`, and `oascpp_conformance_tests` (100% required `draft2020-12`) pass with zero compiler warnings under `-Wall -Wextra -Wpedantic` / `/W4`.
2. ASan + UBSan build (`-DOASCPP_ENABLE_SANITIZERS=ON`) passes cleanly.
3. Core static library `liboascpp.a` remains free of `<regex>`, `<iostream>`, `<sstream>`, `nlohmann/json`, and `yaml-cpp`.
4. `examples/user_registration` demonstrates loading an OpenAPI 3.1 spec (JSON and/or YAML), validating input, and decoding directly into C++ structs via `openapi::Document::decode_request_body`.
5. Version bumped to `0.5.0` with updated `README.md` and `CHANGELOG.md`.
