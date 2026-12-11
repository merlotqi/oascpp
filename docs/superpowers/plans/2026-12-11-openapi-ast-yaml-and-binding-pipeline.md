# OpenAPI 3.1 Semantic Model (AST), YAML Adapter, and Full Binding Pipeline Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver `oascpp` `0.5.0` with an optional `yaml-cpp` adapter, an immutable OpenAPI 3.1 Semantic Model (`openapi::Document`) backed by a shared `SchemaCompileSession`, full-featured `Bindings` (`map`/`unordered_map`, `enum`, `custom`, `variant` with `discriminator` + `oneOf`, Schema `default` fallback), and a one-step validate-and-decode pipeline.

**Architecture:** `adapters/yaml_cpp.hpp` converts YAML 1.2 documents into the existing `ParsedDocument` arena with zero core dependency. `oascpp::openapi::Document` parses and validates OpenAPI 3.1 documents, resolves OpenAPI `$ref`s (`PathItem`, `Parameter`, `RequestBody`, `Response`) with cycle detection, and compiles all component and inline schemas into one shared `schema::CompiledSchema`. `oascpp::Bindings` remains header-only, gains non-throwing `Result<void>` registration, `DecodeResult<T>::from_diagnostics`, dictionaries, enums, custom decoders, polymorphic variants, and Schema `default` fallback via `schema::inspect.hpp` + `CompiledSchema::keyword_value("default")`.

**Tech Stack:** C++17 (zero third-party core dependencies; core free of `<regex>`, `<iostream>`, `<sstream>`), CMake 3.16+, GoogleTest v1.16.0, optional `nlohmann/json` and `yaml-cpp`, ASan/UBSan (`OASCPP_ENABLE_SANITIZERS`).

**Design Spec:** `docs/superpowers/specs/2026-12-11-openapi-ast-yaml-and-binding-pipeline-design.md`

---

## File Map

### Created Files
- `include/oascpp/adapters/yaml_cpp.hpp` — self-detecting `yaml-cpp` -> `ParsedDocument` adapter
- `include/oascpp/openapi/model.hpp` — `Info`, `MediaType`, `Parameter`, `RequestBody`, `Response`, `Operation`, `PathItem`
- `include/oascpp/openapi/document.hpp` — `CompileOptions`, `openapi::Document` (lookups, `validate_*`, template `decode_*`)
- `include/oascpp/openapi/openapi.hpp` — umbrella header
- `src/openapi/document.cpp` — `openapi::Document` lookups, media-type/status matching, `validate_*`
- `src/openapi/compiler.cpp` — OpenAPI 3.1 compiler, structural validation, OpenAPI `$ref` resolver + cycle guard
- `tests/test_yaml_cpp.cpp` — YAML adapter tests
- `tests/test_openapi_document.cpp` — OpenAPI 3.1 AST, `$ref`, validation, and one-step decode tests

### Modified Files
- `CMakeLists.txt` — add `src/openapi/document.cpp`, `src/openapi/compiler.cpp`, bump version to `0.5.0`
- `tests/CMakeLists.txt` — add `test_yaml_cpp.cpp`, `test_openapi_document.cpp`, optional `find_package(yaml-cpp QUIET)`
- `include/oascpp/binding.hpp` — `DecodeOptions`, `DecodeResult` factories, non-throwing `Result<void>`, `map`/`unordered_map`, `bind_enum`, `bind_custom`, `bind_variant` + `oneOf`, Schema `default` fallback
- `include/oascpp/oascpp.hpp` — include `<oascpp/openapi/openapi.hpp>`
- `include/oascpp/version.hpp` — bump to `0.5.0`
- `tests/test_binding.cpp` — add tests for all new `Bindings` features
- `examples/user_registration/main.cpp` — use `openapi::Document::compile` + `decode_request_body`
- `README.md`, `CHANGELOG.md` — document `0.5.0`

---

### Task 1: Optional `yaml-cpp` Adapter (P1)

**Files:**
- Create: `include/oascpp/adapters/yaml_cpp.hpp`
- Create: `tests/test_yaml_cpp.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_yaml_cpp.cpp` and optional `find_package(yaml-cpp QUIET)`)

- [ ] **Step 1: Write `tests/test_yaml_cpp.cpp` and wire optional `yaml-cpp` lookup in `tests/CMakeLists.txt`**

Create `tests/test_yaml_cpp.cpp`:

```cpp
#include <gtest/gtest.h>

#include <oascpp/adapters/yaml_cpp.hpp>

#if OASCPP_HAS_YAML_CPP

#include <cstdint>
#include <string>

namespace {

namespace yadapter = oascpp::adapters::yaml_cpp;

TEST(OascppYamlCpp, parses_yaml_1_2_scalars_sequences_and_mappings) {
  const char* input = R"(
openapi: "3.1.0"
quoted_bool: "true"
quoted_num: "123"
flag_true: true
flag_false: false
empty_null: null
tilde_null: ~
signed_int: -42
unsigned_int: 18446744073709551615
real_num: 3.5
tags:
  - pet
  - store
nested:
  ok: true
)";
  const auto doc = yadapter::try_parse(input);
  ASSERT_TRUE(doc.has_value()) << doc.error().message;
  const oascpp::ValueView root = doc.value().root();
  ASSERT_TRUE(root.is_object());
  EXPECT_TRUE(root.find("openapi").is_string());
  EXPECT_EQ(root.find("openapi").as_string(), "3.1.0");
  EXPECT_TRUE(root.find("quoted_bool").is_string());
  EXPECT_EQ(root.find("quoted_bool").as_string(), "true");
  EXPECT_TRUE(root.find("quoted_num").is_string());
  EXPECT_EQ(root.find("quoted_num").as_string(), "123");
  EXPECT_TRUE(root.find("flag_true").is_boolean() && root.find("flag_true").as_boolean());
  EXPECT_TRUE(root.find("flag_false").is_boolean() && !root.find("flag_false").as_boolean());
  EXPECT_TRUE(root.find("empty_null").is_null());
  EXPECT_TRUE(root.find("tilde_null").is_null());
  EXPECT_TRUE(root.find("signed_int").is_integer() && root.find("signed_int").as_integer() == -42);
  EXPECT_TRUE(root.find("unsigned_int").is_integer());
  EXPECT_TRUE(root.find("unsigned_int").as_number().is_unsigned);
  EXPECT_EQ(root.find("unsigned_int").as_number().as_unsigned, std::numeric_limits<std::uint64_t>::max());
  EXPECT_TRUE(root.find("real_num").is_real());
  EXPECT_DOUBLE_EQ(root.find("real_num").as_double(), 3.5);
  ASSERT_TRUE(root.find("tags").is_array());
  EXPECT_EQ(root.find("tags").size(), 2u);
  EXPECT_EQ(root.find("tags").at(0).as_string(), "pet");
  EXPECT_TRUE(root.find("nested").find("ok").as_boolean());
}

TEST(OascppYamlCpp, expands_aliases_and_rejects_excessive_depth_or_non_scalar_keys) {
  const char* with_alias = R"(
base: &b
  count: 7
copy: *b
)";
  const auto ok = yadapter::try_parse(with_alias);
  ASSERT_TRUE(ok.has_value()) << ok.error().message;
  EXPECT_EQ(ok.value().root().find("copy").find("count").as_integer(), 7);

  // Exceeding max_depth fails with parse_error.
  const auto too_deep = yadapter::try_parse("a: { b: { c: 1 } }", /*max_depth=*/2);
  EXPECT_FALSE(too_deep.has_value());
  EXPECT_EQ(too_deep.error().code, oascpp::ErrorCode::parse_error);

  // Non-scalar map key fails with parse_error.
  const auto bad_key = yadapter::try_parse("[1, 2]: value\n");
  EXPECT_FALSE(bad_key.has_value());
  EXPECT_EQ(bad_key.error().code, oascpp::ErrorCode::parse_error);
}

}  // namespace

#else

TEST(OascppYamlCpp, header_compiles_cleanly_without_yaml_cpp) {
  EXPECT_EQ(OASCPP_HAS_YAML_CPP, 0);
}

#endif
```

In `tests/CMakeLists.txt`, add `test_yaml_cpp.cpp` to `oascpp_tests` and add optional lookup:

```cmake
find_package(yaml-cpp QUIET)
if(yaml-cpp_FOUND)
  if(TARGET yaml-cpp::yaml-cpp)
    target_link_libraries(oascpp_tests PRIVATE yaml-cpp::yaml-cpp)
  elseif(TARGET yaml-cpp)
    target_link_libraries(oascpp_tests PRIVATE yaml-cpp)
  endif()
endif()
```

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`include/oascpp/adapters/yaml_cpp.hpp` not found).

- [ ] **Step 3: Implement `include/oascpp/adapters/yaml_cpp.hpp`**

Create `include/oascpp/adapters/yaml_cpp.hpp` using `__has_include(<yaml-cpp/yaml.h>)`:
- `parse_scalar(DocumentBuilder& builder, const YAML::Node& node)`:
  - If `node.Tag() == "!"` (quoted in `yaml-cpp`), return `builder.make_string(raw)`.
  - If `raw.empty() || raw == "null" || raw == "Null" || raw == "NULL" || raw == "~"`, return `builder.make_null()`.
  - If `raw == "true" || raw == "True" || raw == "TRUE"`, return `builder.make_boolean(true)`.
  - If `raw == "false" || raw == "False" || raw == "FALSE"`, return `builder.make_boolean(false)`.
  - Parse strict decimal signed/unsigned 64-bit integer (`std::strtoll` / `std::strtoull` checking `errno == 0`, `end == raw.data() + raw.size()`, no leading whitespace, valid sign/digits) -> `make_integer` / `make_unsigned`.
  - Parse strict finite `double` (`std::strtod` checking `errno == 0`, `end == raw.data() + raw.size()`, `std::isfinite(val)`, no leading whitespace) -> `make_real`.
  - Fallback -> `builder.make_string(raw)`.
- `build_node(DocumentBuilder& builder, const YAML::Node& node, std::size_t depth, std::size_t max_depth)`:
  - If `depth > max_depth`, throw `std::runtime_error("YAML nesting depth exceeded")` (caught by `try_parse` -> `ErrorCode::parse_error`).
  - Handle `Null`/`Undefined`, `Scalar`, `Sequence`, `Map` (reject `!it->first.IsScalar()` with `std::runtime_error("YAML mapping key must be a scalar")`).
- Implement `parse(std::string_view input, std::size_t max_depth = 128)` and `try_parse(std::string_view input, std::size_t max_depth = 128) noexcept`.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 3` (zero warnings).

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/adapters/yaml_cpp.hpp tests/test_yaml_cpp.cpp tests/CMakeLists.txt
git commit -m "feat(adapters): add optional self-detecting yaml-cpp adapter"
```

---

### Task 2: OpenAPI 3.1 Semantic Model Headers & Document Lookups / Validation (P2a)

**Files:**
- Create: `include/oascpp/openapi/model.hpp`
- Create: `include/oascpp/openapi/document.hpp`
- Create: `include/oascpp/openapi/openapi.hpp`
- Create: `src/openapi/document.cpp`
- Modify: `include/oascpp/oascpp.hpp` (include `<oascpp/openapi/openapi.hpp>`)
- Modify: `CMakeLists.txt` (add `src/openapi/document.cpp`)

- [ ] **Step 1: Create `include/oascpp/openapi/model.hpp`, `include/oascpp/openapi/document.hpp`, and `include/oascpp/openapi/openapi.hpp`**

Create `include/oascpp/openapi/model.hpp` with exact structs from Spec §3 P2:
- `Info`, `MediaType`, `Parameter`, `RequestBody` (with `find_media_type(std::string_view)`), `Response` (with `find_media_type(std::string_view)`), `Operation` (with `find_response(int status_code)`), `PathItem`.

Create `include/oascpp/openapi/document.hpp`:
- `CompileOptions` (`registry`, `document_loader`, `base_uri`, `extension_vocabularies`, `max_schemas`, `max_documents`, `max_depth`).
- `class Document`:
  - `static Result<Document> compile(ParsedDocument document, CompileOptions options = {});`
  - `valid()`, `openapi_version()`, `info()`, `schemas()`, `source_view(schema::DocumentRef)`.
  - `find_schema(std::string_view)`, `find_operation(std::string_view operation_id)`, `find_operation(std::string_view method, std::string_view path_template)`, `find_path(std::string_view)`, `operations()`, `paths()`.
  - `validate_schema`, `validate_request_body` (both overloads), `validate_response_body` (both overloads).
  - Private members:
    - `std::shared_ptr<const ParsedDocument> root_document_;`
    - `schema::CompiledSchema compiled_schemas_;`
    - `std::string openapi_version_;`
    - `Info info_;`
    - `std::unordered_map<std::string, schema::SchemaId> component_schemas_;`
    - `std::vector<Operation> operations_;`
    - `std::vector<PathItem> paths_;`
    - `std::unordered_map<std::string, std::size_t> operation_by_id_;`
    - `std::unordered_map<std::string, std::size_t> path_by_template_;`
    - `friend class detail::OpenApiCompiler;`

Create `include/oascpp/openapi/openapi.hpp` including `model.hpp` and `document.hpp`, and include `<oascpp/openapi/openapi.hpp>` in `include/oascpp/oascpp.hpp`.

- [ ] **Step 2: Implement `src/openapi/document.cpp`**

Implement:
- `normalize_media_type(std::string_view mt)`: strip anything from `;` onward, trim ASCII whitespace, ASCII-lowercase.
- `RequestBody::find_media_type` and `Response::find_media_type`: compare normalized media types.
- `Operation::find_response(int status_code)`:
  1. Exact match `std::to_string(status_code)` (e.g. `"200"`).
  2. Range match `std::to_string(status_code / 100) + "XX"` (case-insensitive for `"2xx"` / `"2XX"`, when `status_code >= 100 && status_code <= 599`).
  3. Fallback `"default"`.
- `Document::find_schema`, `find_operation(operation_id)`, `find_operation(method, path_template)` (ASCII-lowercase `method` before comparing), `find_path`, `source_view`.
- `Document::validate_schema`, `validate_request_body`, `validate_response_body`:
  - Helper `make_error_result(ErrorCode, std::string)` returning a `ValidationResult` with one error.
  - Default `AccessMode::request` in `validate_request_body` and `AccessMode::response` in `validate_response_body` when `options.access_mode == AccessMode::none`.
  - Dispatch to `schema::validate(compiled_schemas_, schema_id, instance, options)`.
- Register `src/openapi/document.cpp` in `CMakeLists.txt`.

- [ ] **Step 3: Build to verify headers and `document.cpp` compile cleanly**

Run: `cmake --build build`
Expected: Zero warnings (note: `Document::compile` is implemented in Task 3, so nothing calls it yet).

- [ ] **Step 4: Commit**

```bash
git add CMakeLists.txt include/oascpp/oascpp.hpp include/oascpp/openapi/model.hpp include/oascpp/openapi/document.hpp include/oascpp/openapi/openapi.hpp src/openapi/document.cpp
git commit -m "feat(openapi): add OpenAPI 3.1 semantic model headers and Document lookups/validation"
```

---

### Task 3: OpenAPI 3.1 Compiler, Structural Validator & `$ref` Resolver (P2b)

**Files:**
- Create: `src/openapi/compiler.cpp`
- Modify: `CMakeLists.txt` (add `src/openapi/compiler.cpp`)
- Create: `tests/test_openapi_document.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_openapi_document.cpp`)

- [ ] **Step 1: Write failing tests in `tests/test_openapi_document.cpp`**

Create `tests/test_openapi_document.cpp`:

```cpp
#include <gtest/gtest.h>

#include <memory>
#include <oascpp/openapi/openapi.hpp>

#include "json_dsl.hpp"

namespace {

namespace oas = oascpp::openapi;
namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

Json make_petstore_spec() {
  return Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Petstore"}, {"version", "1.0.0"}})},
      {"paths", Json::object({
          {"/pets", Json::object({
              {"parameters", Json::array({
                  Json::object({{"name", "X-Trace"}, {"in", "header"}, {"schema", Json::object({{"type", "string"}})}}),
              })},
              {"post", Json::object({
                  {"operationId", "createPet"},
                  {"requestBody", Json::object({{"$ref", "#/components/requestBodies/CreatePetBody"}})},
                  {"responses", Json::object({
                      {"201", Json::object({{"$ref", "#/components/responses/PetCreated"}})},
                      {"4XX", Json::object({
                          {"description", "Client error"},
                          {"content", Json::object({
                              {"application/json", Json::object({
                                  {"schema", Json::object({{"type", "object"}, {"required", Json::array({"error"})}})},
                              })},
                          })},
                      })},
                      {"default", Json::object({
                          {"description", "Fallback"},
                          {"content", Json::object({
                              {"application/json", Json::object({{"schema", Json::object({{"type", "object"}})}})},
                          })},
                      })},
                  })},
              })},
          })},
      })},
      {"components", Json::object({
          {"schemas", Json::object({
              {"Pet", Json::object({
                  {"type", "object"},
                  {"properties", Json::object({
                      {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                      {"secret", Json::object({{"type", "string"}, {"writeOnly", true}})},
                      {"name", Json::object({{"type", "string"}, {"minLength", 1}})},
                  })},
                  {"required", Json::array({"name"})},
              })},
          })},
          {"requestBodies", Json::object({
              {"CreatePetBody", Json::object({
                  {"required", true},
                  {"content", Json::object({
                      {"application/json", Json::object({
                          {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                      })},
                  })},
              })},
          })},
          {"responses", Json::object({
              {"PetCreated", Json::object({
                  {"description", "Created"},
                  {"content", Json::object({
                      {"application/json", Json::object({
                          {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                      })},
                  })},
              })},
          })},
      })},
  });
}

TEST(OascppOpenApi, compiles_valid_3_1_document_and_validates_request_and_response) {
  const auto compiled = oas::Document::compile(make_document(make_petstore_spec()));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oas::Document& api = compiled.value();

  EXPECT_TRUE(api.valid());
  EXPECT_EQ(api.openapi_version(), "3.1.0");
  EXPECT_EQ(api.info().title, "Petstore");
  EXPECT_NE(api.find_schema("Pet"), js::no_schema);

  const oas::Operation* op = api.find_operation("createPet");
  ASSERT_NE(op, nullptr);
  EXPECT_EQ(api.find_operation("POST", "/pets"), op);
  EXPECT_EQ(op->parameters.size(), 1u);
  EXPECT_EQ(op->parameters[0].name, "X-Trace");

  // Request body automatically enforces AccessMode::request (rejects readOnly `id`).
  const auto ok_req = api.validate_request_body("createPet", "application/json; charset=utf-8",
                                                make_document(Json::object({{"name", "Milo"}, {"secret", "s"}})).root());
  EXPECT_TRUE(ok_req.ok());

  const auto ro_req = api.validate_request_body("createPet", "application/json",
                                                make_document(Json::object({{"id", 1}, {"name", "Milo"}})).root());
  EXPECT_FALSE(ro_req.ok());
  EXPECT_EQ(ro_req.first_error_code(), ErrorCode::object_read_only_property);

  // Response body automatically enforces AccessMode::response (rejects writeOnly `secret`).
  const auto ok_resp = api.validate_response_body("createPet", 201, "application/json",
                                                  make_document(Json::object({{"id", 1}, {"name", "Milo"}})).root());
  EXPECT_TRUE(ok_resp.ok());

  const auto wo_resp = api.validate_response_body("createPet", 201, "application/json",
                                                  make_document(Json::object({{"name", "Milo"}, {"secret", "s"}})).root());
  EXPECT_FALSE(wo_resp.ok());
  EXPECT_EQ(wo_resp.first_error_code(), ErrorCode::object_write_only_property);

  // Range ("4XX") and fallback ("default") response matching.
  EXPECT_TRUE(api.validate_response_body("createPet", 404, "application/json",
                                         make_document(Json::object({{"error", "not found"}})).root()).ok());
  EXPECT_FALSE(api.validate_response_body("createPet", 404, "application/json",
                                          make_document(Json::object({})).root()).ok());
  EXPECT_TRUE(api.validate_response_body("createPet", 503, "application/json",
                                         make_document(Json::object({})).root()).ok());

  // Missing operation / media type errors.
  EXPECT_EQ(api.validate_request_body("unknownOp", "application/json", make_document(Json::object({})).root())
                .first_error_code(),
            ErrorCode::route_not_found);
  EXPECT_EQ(api.validate_request_body("createPet", "text/plain", make_document(Json::object({})).root())
                .first_error_code(),
            ErrorCode::media_type_unsupported);
}

TEST(OascppOpenApi, rejects_openapi_3_0_duplicate_operation_id_and_circular_ref) {
  const auto oas30 = oas::Document::compile(make_document(Json::object({
      {"openapi", "3.0.3"},
      {"info", Json::object({{"title", "Old"}, {"version", "1.0"}})},
      {"paths", Json::object({})},
  })));
  EXPECT_FALSE(oas30.has_value());
  EXPECT_EQ(oas30.error().code, ErrorCode::unsupported_dialect);

  const auto dup_op = oas::Document::compile(make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Dup"}, {"version", "1.0"}})},
      {"paths", Json::object({
          {"/a", Json::object({{"get", Json::object({{"operationId", "same"}, {"responses", Json::object({})}})}})},
          {"/b", Json::object({{"get", Json::object({{"operationId", "same"}, {"responses", Json::object({})}})}})},
      })},
  })));
  EXPECT_FALSE(dup_op.has_value());
  EXPECT_EQ(dup_op.error().code, ErrorCode::invalid_value);

  const auto cycle = oas::Document::compile(make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Cycle"}, {"version", "1.0"}})},
      {"paths", Json::object({
          {"/x", Json::object({{"$ref", "#/components/pathItems/Loop"}})},
      })},
      {"components", Json::object({
          {"pathItems", Json::object({{"Loop", Json::object({{"$ref", "#/components/pathItems/Loop"}})}})},
      })},
  })));
  EXPECT_FALSE(cycle.has_value());
  EXPECT_EQ(cycle.error().code, ErrorCode::circular_reference);
}

}  // namespace
```

Add `test_openapi_document.cpp` to `tests/CMakeLists.txt` and `src/openapi/compiler.cpp` to `CMakeLists.txt`.

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (undefined reference to `openapi::Document::compile`).

- [ ] **Step 3: Implement `src/openapi/compiler.cpp`**

Implement `detail::OpenApiCompiler` and `Document::compile`:
- Reuse `src/schema/detail/uri.hpp` (`resolve_uri`, `canonical_uri`, `uri_fragment`, `percent_decode`) for OpenAPI `$ref` resolution.
- Maintain `doc_uris_` + `doc_by_uri_` + `std::vector<const ParsedDocument*> docs_` (index 0 = root) + `SchemaCompileSession session_` (initialized with `default_dialect = Dialect::openapi31`, or resolved from root `jsonSchemaDialect`, plus `registry`, `document_loader`, `base_uri`, `extension_vocabularies`, limits).
- Helper `resolve_openapi_object(std::uint32_t doc_index, ValueView obj, std::vector<std::uint64_t>& active_refs)`:
  - While `obj.is_object()` and `obj.find("$ref")` is a valid string:
    - Key `(doc_index << 32) | obj.index()` checked against `active_refs`; if already present -> fail `ErrorCode::circular_reference`.
    - Push key, resolve URI + JSON Pointer fragment (loading external document via `registry` / `document_loader` and adding it to `session_.add_document(...)` if new), follow JSON Pointer tokens with `percent_decode` + `unescape_pointer_token`.
    - If target invalid -> fail `ErrorCode::unresolved_reference`.
  - Return resolved `{target_doc_index, target_view}`.
- Validate:
  - Root is object; `openapi` is string starting with `"3.1."` (if `"3.0."` or `"2."` -> `ErrorCode::unsupported_dialect`; else `ErrorCode::invalid_value` / `missing_field`).
  - `info` is object with string `title` and string `version`.
  - At least one of `paths`, `components`, `webhooks` is present.
  - Compile `components.schemas` entries into `session_.add_entry(DocumentRef{0, member.index()})` and store in `doc.component_schemas_`.
  - Compile `paths`: check each key starts with `'/'`, resolve `PathItem` `$ref`, parse path-level `parameters`, parse each HTTP method (`get`, `put`, `post`, `delete`, `options`, `head`, `patch`, `trace`), check `operationId` uniqueness, merge path + operation `parameters` (operation overrides same `(name, location)`), resolve `requestBody` & `responses` `$ref`s, compile every `MediaType.schema` and `Parameter.schema` via `session_.add_entry(DocumentRef{target_doc, schema_view.index()})`.
  - Call `std::move(session_).finish()`, move `CompiledSchema` into `doc.compiled_schemas_`, return `doc`.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 3` (all `OascppOpenApi.*` tests pass).

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt tests/CMakeLists.txt src/openapi/compiler.cpp tests/test_openapi_document.cpp
git commit -m "feat(openapi): implement OpenAPI 3.1 compiler, structural validator, and $ref resolver"
```

---

### Task 4: `Bindings` Upgrade — Non-Throwing `Result<void>`, `DecodeResult` Factories, Maps, Enums, Custom Decoders (P3a)

**Files:**
- Modify: `include/oascpp/binding.hpp`
- Test: `tests/test_binding.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_binding.cpp`**

Append tests to `tests/test_binding.cpp`:

```cpp
enum class PetStatus { available, pending, sold };

struct CustomTag {
  std::string upper;
};

struct MapOwner {
  std::map<std::string, int> counts;
  std::unordered_map<std::string, std::string> labels;
  PetStatus status = PetStatus::available;
  CustomTag tag;
};

TEST(Oascpp, binding_decodes_maps_enums_custom_types_and_rejects_duplicate_registration) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind_enum<PetStatus>({
      {"available", PetStatus::available},
      {"pending", PetStatus::pending},
      {"sold", PetStatus::sold},
  }).has_value());
  ASSERT_TRUE(bindings.bind_custom<CustomTag>([](oascpp::ValueView input) -> oascpp::Result<CustomTag> {
    if (!input.is_string()) {
      return oascpp::Error{oascpp::ErrorCode::type_mismatch, "expected string for CustomTag"};
    }
    std::string s(input.as_string());
    for (char& c : s) {
      if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return CustomTag{std::move(s)};
  }).has_value());
  ASSERT_TRUE(OASCPP_BIND(bindings, MapOwner,
                          oascpp::field("counts", &MapOwner::counts),
                          oascpp::field("labels", &MapOwner::labels),
                          oascpp::field("status", &MapOwner::status),
                          oascpp::field("tag", &MapOwner::tag)).has_value());

  // Duplicate registration returns Result<void> error instead of throwing.
  const auto dup = OASCPP_BIND(bindings, MapOwner, oascpp::field("counts", &MapOwner::counts));
  EXPECT_FALSE(dup.has_value());
  EXPECT_EQ(dup.error().code, oascpp::ErrorCode::invalid_value);

  const auto doc = make_document(Json::object({
      {"counts", Json::object({{"cats", 2}, {"dogs", 3}})},
      {"labels", Json::object({{"env", "prod"}})},
      {"status", "pending"},
      {"tag", "vip"},
  }));
  const auto res = bindings.decode<MapOwner>(doc.root());
  ASSERT_TRUE(res.has_value());
  EXPECT_EQ(res.value().counts.at("cats"), 2);
  EXPECT_EQ(res.value().labels.at("env"), "prod");
  EXPECT_EQ(res.value().status, PetStatus::pending);
  EXPECT_EQ(res.value().tag.upper, "VIP");

  const auto bad_enum = make_document(Json::object({
      {"counts", Json::object({})},
      {"labels", Json::object({})},
      {"status", "unknown"},
      {"tag", "vip"},
  }));
  const auto bad_res = bindings.decode<MapOwner>(bad_enum.root());
  EXPECT_FALSE(bad_res.has_value());
  EXPECT_EQ(bad_res.diagnostics().first_error_code(), oascpp::ErrorCode::enum_mismatch);
  EXPECT_EQ(bad_res.diagnostics().first_error()->instance_path.to_string(), "/status");
}
```

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`bind_enum`, `bind_custom` not defined).

- [ ] **Step 3: Update `include/oascpp/binding.hpp`**

- Add `<map>` and `<oascpp/result.hpp>` includes; remove `<stdexcept>`.
- Add static factories on `DecodeResult<T>`:
  ```cpp
  [[nodiscard]] static DecodeResult<T> from_value(T value) {
    return DecodeResult<T>(std::in_place_index<0>, std::move(value));
  }
  [[nodiscard]] static DecodeResult<T> from_diagnostics(ValidationResult errors) {
    return DecodeResult<T>(std::in_place_index<1>, std::move(errors));
  }
  ```
- Add `detail::is_bound_map<T>` trait matching `std::map<std::string, V, ...>` and `std::unordered_map<std::string, V, ...>`.
- Change `Bindings::bind` to return `Result<void>` (returning `Error{ErrorCode::invalid_value, "C++ type is already registered"}` on duplicate).
- Add `bind_enum<E>(std::initializer_list<std::pair<std::string_view, E>>)` storing a decoder in `decoders_` (checking `std::is_enum_v<E>`), expecting string input and reporting `ErrorCode::enum_mismatch` on unknown string.
- Add `bind_custom<T>(Fn&&)` storing a decoder in `custom_decoders_` checked **first** in `decode_value<T>` (before primitives/containers/structs).
- Add `else if constexpr (detail::is_bound_map<T>)` branch in `decode_value` decoding each object member with `context.path.push_key(member.key())`.
- Add `else if constexpr (std::is_enum_v<T>)` branch looking up `decoders_.find(typeid(T))` (reporting `binding_not_registered` if absent).

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 3`

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/binding.hpp tests/test_binding.cpp
git commit -m "feat(binding): add Result<void> registration, maps, enums, and custom decoders"
```

---

### Task 5: `Bindings` Upgrade — Polymorphic `std::variant<Ts...>` (`bind_variant` + `oneOf`) (P3b)

**Files:**
- Modify: `include/oascpp/binding.hpp`
- Test: `tests/test_binding.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_binding.cpp`**

Append to `tests/test_binding.cpp`:

```cpp
struct Cat {
  std::string pet_type;
  int lives = 0;
};

struct Dog {
  std::string pet_type;
  bool good_boy = false;
};

using PetVariant = std::variant<Cat, Dog>;
using ScalarOrList = std::variant<int, std::string>;

TEST(Oascpp, binding_decodes_discriminated_and_generic_variants) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, Cat,
                          oascpp::field("petType", &Cat::pet_type),
                          oascpp::field("lives", &Cat::lives)).has_value());
  ASSERT_TRUE(OASCPP_BIND(bindings, Dog,
                          oascpp::field("petType", &Dog::pet_type),
                          oascpp::field("goodBoy", &Dog::good_boy)).has_value());
  ASSERT_TRUE(bindings.bind_variant<PetVariant>("petType",
                                                oascpp::variant_case<Cat>("cat"),
                                                oascpp::variant_case<Dog>("dog")).has_value());

  const auto cat_doc = make_document(Json::object({{"petType", "cat"}, {"lives", 9}}));
  const auto cat_res = bindings.decode<PetVariant>(cat_doc.root());
  ASSERT_TRUE(cat_res.has_value());
  ASSERT_TRUE(std::holds_alternative<Cat>(cat_res.value()));
  EXPECT_EQ(std::get<Cat>(cat_res.value()).lives, 9);

  // Missing discriminator reports missing_field; unknown tag reports enum_mismatch.
  const auto no_tag = bindings.decode<PetVariant>(make_document(Json::object({{"lives", 9}})).root());
  EXPECT_FALSE(no_tag.has_value());
  EXPECT_EQ(no_tag.diagnostics().first_error_code(), oascpp::ErrorCode::missing_field);

  const auto bad_tag = bindings.decode<PetVariant>(make_document(Json::object({{"petType", "bird"}})).root());
  EXPECT_FALSE(bad_tag.has_value());
  EXPECT_EQ(bad_tag.diagnostics().first_error_code(), oascpp::ErrorCode::enum_mismatch);

  // Generic std::variant (oneOf) without discriminator.
  const auto int_res = bindings.decode<ScalarOrList>(make_document(Json(42)).root());
  ASSERT_TRUE(int_res.has_value());
  EXPECT_EQ(std::get<int>(int_res.value()), 42);

  const auto str_res = bindings.decode<ScalarOrList>(make_document(Json("hi")).root());
  ASSERT_TRUE(str_res.has_value());
  EXPECT_EQ(std::get<std::string>(str_res.value()), "hi");

  const auto bad_var = bindings.decode<ScalarOrList>(make_document(Json(true)).root());
  EXPECT_FALSE(bad_var.has_value());
  EXPECT_EQ(bad_var.diagnostics().first_error_code(), oascpp::ErrorCode::composition_one_of);
}
```

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`bind_variant`, `variant_case` not defined).

- [ ] **Step 3: Implement `VariantCase`, `variant_case`, `bind_variant`, and generic `std::variant` decoding in `include/oascpp/binding.hpp`**

- Add `detail::is_bound_variant<T>` trait matching `std::variant<Ts...>`.
- Add `template <class Alt> struct VariantCase { std::string tag; };` and `variant_case<Alt>(std::string_view tag)`.
- Implement `bind_variant<Variant, Cases...>(std::string_view discriminator_property, Cases... cases)`:
  - Stores a decoder in `decoders_` keyed by `typeid(Variant)`:
    - Requires `input.is_object()`.
    - Looks up `const ValueView disc = input.find(discriminator_property)`.
    - If `!disc.valid()`, pushes `discriminator_property`, reports `ErrorCode::missing_field`, pops, returns `false`.
    - If `!disc.is_string()`, pushes `discriminator_property`, reports `ErrorCode::type_mismatch`, pops, returns `false`.
    - Dispatches via fold expression over `cases...`: when `disc.as_string() == c.tag`, constructs `Alt alt{}`, decodes with `bindings.decode_value(context, input, alt)`, assigns `*static_cast<Variant*>(destination) = std::move(alt)` on success.
    - If no case matched, pushes `discriminator_property`, reports `ErrorCode::enum_mismatch`, pops, returns `false`.
- In `decode_value<T>`, add `else if constexpr (detail::is_bound_variant<T>)`:
  - First check `decoders_.find(typeid(T))`; if found (discriminator registered), invoke it.
  - Otherwise, run generic `oneOf` helper `decode_variant_one_of<0>(context, input, output)` trying each alternative `std::variant_alternative_t<I, T>` with an isolated `DecodeContext` (sharing schema context); if `matches == 1`, assign matched value and return `true`; else report `ErrorCode::composition_one_of` and return `false`.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 3`

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/binding.hpp tests/test_binding.cpp
git commit -m "feat(binding): add discriminated bind_variant and generic std::variant oneOf decoding"
```

---

### Task 6: `Bindings` Upgrade — Schema-Aware `default` Value Fallback (P3c)

**Files:**
- Modify: `include/oascpp/binding.hpp` (add `DecodeOptions`, schema-aware `decode<T>` overload, `default` lookup via `inspect.hpp`)
- Test: `tests/test_binding.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_binding.cpp`**

Append to `tests/test_binding.cpp`:

```cpp
#include <oascpp/schema/schema.hpp>

struct NestedDefaults {
  int retries = 0;
};

struct ConfigDefaults {
  std::string host;
  int port = 0;
  NestedDefaults nested;
};

TEST(Oascpp, binding_applies_schema_default_values_when_fields_are_missing) {
  const auto schema_doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
          {"host", Json::object({{"type", "string"}, {"default", "localhost"}})},
          {"port", Json::object({{"type", "integer"}, {"default", 8080}})},
          {"nested", Json::object({
              {"type", "object"},
              {"default", Json::object({})},
              {"properties", Json::object({
                  {"retries", Json::object({{"type", "integer"}, {"default", 3}})},
              })},
          })},
      })},
  }));
  const auto schema = oascpp::schema::Schema::compile(schema_doc);
  ASSERT_TRUE(schema.has_value());

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, NestedDefaults, oascpp::field("retries", &NestedDefaults::retries)).has_value());
  ASSERT_TRUE(OASCPP_BIND(bindings, ConfigDefaults,
                          oascpp::field("host", &ConfigDefaults::host),
                          oascpp::field("port", &ConfigDefaults::port),
                          oascpp::field("nested", &ConfigDefaults::nested)).has_value());

  const auto empty_input = make_document(Json::object({}));
  const auto res = bindings.decode<ConfigDefaults>(empty_input.root(), schema.value().compiled(),
                                                   schema.value().compiled().root());
  ASSERT_TRUE(res.has_value());
  EXPECT_EQ(res.value().host, "localhost");
  EXPECT_EQ(res.value().port, 8080);
  EXPECT_EQ(res.value().nested.retries, 3);

  // Disabling apply_defaults restores missing_field errors.
  oascpp::DecodeOptions no_defaults;
  no_defaults.apply_defaults = false;
  const auto strict = bindings.decode<ConfigDefaults>(empty_input.root(), schema.value().compiled(),
                                                      schema.value().compiled().root(), no_defaults);
  EXPECT_FALSE(strict.has_value());
  EXPECT_EQ(strict.diagnostics().first_error_code(), oascpp::ErrorCode::missing_field);
}
```

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`DecodeOptions` and 4-arg `decode` overload do not exist).

- [ ] **Step 3: Implement `DecodeOptions` and schema-aware `default` fallback in `include/oascpp/binding.hpp`**

- Include `<oascpp/schema/compiled_schema.hpp>` and `<oascpp/schema/inspect.hpp>`.
- Define `struct DecodeOptions { bool apply_defaults = true; };`.
- Add `const schema::CompiledSchema* schema = nullptr;`, `schema::SchemaId current_schema = schema::no_schema;`, and `DecodeOptions options;` to `detail::DecodeContext`.
- Add overload `Bindings::decode<T>(ValueView input, const schema::CompiledSchema& schema, schema::SchemaId entry, DecodeOptions options = {}) const`.
- In `decode_member`:
  - Save `const schema::SchemaId saved_schema = context.current_schema;`.
  - Resolve member schema candidates via `schema::property_schemas(*context.schema, saved_schema, field.name)` when `context.schema != nullptr && saved_schema != schema::no_schema`.
  - Set `context.current_schema = candidates.empty() ? schema::no_schema : candidates.front()`.
  - Look up `ValueView member_view = input.find(field.name)`.
  - If `!member_view.valid() && context.options.apply_defaults && context.schema != nullptr`:
    - Scan `candidates` for `ValueView def = context.schema->keyword_value(cand, "default")`; if `def.valid()`, set `member_view = def` and break.
  - Call `decode_value(context, member_view, output.*field.member)`, restore `context.current_schema = saved_schema`.
- In `decode_value` for `std::vector` and `std::map`: save/restore `context.current_schema` using `schema::item_schemas` / `schema::property_schemas` for each element/entry.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 3`

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/binding.hpp tests/test_binding.cpp
git commit -m "feat(binding): add schema-aware default value fallback"
```

---

### Task 7: One-Step `openapi::Document::decode_*<T>` Pipeline & Updated Example (P4)

**Files:**
- Modify: `include/oascpp/openapi/document.hpp` (add `decode_schema<T>`, `decode_request_body<T>`, `decode_response_body<T>` templates)
- Modify: `tests/test_openapi_document.cpp` (add end-to-end validate-and-decode tests)
- Modify: `examples/user_registration/main.cpp` (use `openapi::Document::compile` + `decode_request_body`)

- [ ] **Step 1: Write failing end-to-end tests in `tests/test_openapi_document.cpp`**

Append to `tests/test_openapi_document.cpp`:

```cpp
struct DecodedPet {
  std::optional<int> id;
  std::string name;
};

TEST(OascppOpenApi, decode_request_and_response_body_runs_validation_then_binding) {
  const auto compiled = oas::Document::compile(make_document(make_petstore_spec()));
  ASSERT_TRUE(compiled.has_value());
  const oas::Document& api = compiled.value();

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, DecodedPet,
                          oascpp::field("id", &DecodedPet::id),
                          oascpp::field("name", &DecodedPet::name)).has_value());

  // Valid request -> decodes directly into DecodedPet.
  const auto ok = api.decode_request_body<DecodedPet>(
      "createPet", "application/json", make_document(Json::object({{"name", "Milo"}})).root(), bindings);
  ASSERT_TRUE(ok.has_value());
  EXPECT_EQ(ok.value().name, "Milo");
  EXPECT_FALSE(ok.value().id.has_value());

  // Schema violation -> returns schema diagnostics without decoding.
  const auto invalid = api.decode_request_body<DecodedPet>(
      "createPet", "application/json", make_document(Json::object({{"name", ""}})).root(), bindings);
  EXPECT_FALSE(invalid.has_value());
  EXPECT_EQ(invalid.diagnostics().first_error_code(), ErrorCode::string_min_length);
  EXPECT_EQ(invalid.diagnostics().first_error()->instance_path.to_string(), "/name");

  // Valid response -> decodes directly into DecodedPet with id.
  const auto resp = api.decode_response_body<DecodedPet>(
      "createPet", 201, "application/json", make_document(Json::object({{"id", 99}, {"name", "Milo"}})).root(), bindings);
  ASSERT_TRUE(resp.has_value());
  ASSERT_TRUE(resp.value().id.has_value());
  EXPECT_EQ(*resp.value().id, 99);
}
```

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`decode_request_body`, `decode_response_body` not defined).

- [ ] **Step 3: Implement `decode_schema<T>`, `decode_request_body<T>`, `decode_response_body<T>` in `include/oascpp/openapi/document.hpp`**

Include `<oascpp/binding.hpp>` in `include/oascpp/openapi/document.hpp` and implement:
- Private helpers on `Document` (in `src/openapi/document.cpp`):
  - `Result<schema::SchemaId> resolve_schema_target(std::string_view schema_name) const;`
  - `Result<schema::SchemaId> resolve_request_body_target(const Operation* op, std::string_view media_type) const;`
  - `Result<schema::SchemaId> resolve_response_body_target(const Operation* op, int status_code, std::string_view media_type) const;`
- Template `decode_with_target<T>(Result<schema::SchemaId> target, ValueView instance, const Bindings& bindings, schema::ValidationOptions vopts, DecodeOptions dopts)`:
  1. If `!target`, build `ValidationResult` with `target.error()` and return `DecodeResult<T>::from_diagnostics(std::move(vr))`.
  2. Run `ValidationResult vr = schema::validate(compiled_schemas_, target.value(), instance, std::move(vopts))`.
  3. If `!vr.ok()`, return `DecodeResult<T>::from_diagnostics(std::move(vr))`.
  4. Return `bindings.decode<T>(instance, compiled_schemas_, target.value(), dopts)`.
- Wire all 5 public `decode_*<T>` overloads (setting default `AccessMode::request` / `AccessMode::response` when caller leaves `AccessMode::none`).
- Refactor `examples/user_registration/main.cpp` to compile `openapi.json` via `oascpp::openapi::Document::compile` and validate/decode via `api.decode_request_body<RegistrationRequest>(...)` (demonstrating the clean end-to-end flow).

- [ ] **Step 4: Build and run tests + examples**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 3` (`oascpp_tests`, `oascpp_example_petstore`, `oascpp_example_user_registration`).

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/openapi/document.hpp src/openapi/document.cpp tests/test_openapi_document.cpp examples/user_registration/main.cpp
git commit -m "feat(openapi): add one-step validate-and-decode pipeline and update user_registration example"
```

---

### Task 8: Version Bump (`0.5.0`), Docs, Conformance & ASan/UBSan Verification

**Files:**
- Modify: `CMakeLists.txt` (`VERSION 0.5.0`)
- Modify: `include/oascpp/version.hpp` (`0.5.0`)
- Modify: `README.md`, `CHANGELOG.md`

- [ ] **Step 1: Bump version to `0.5.0` and update `README.md` and `CHANGELOG.md`**

Update `CMakeLists.txt` (`VERSION 0.5.0`), `include/oascpp/version.hpp` (`OASCPP_VERSION_MINOR 5`, `OASCPP_VERSION_STRING "0.5.0"`), `README.md` (lead with the focused OpenAPI JSON/YAML -> Validate -> C++ Struct workflow), and `CHANGELOG.md` (`## [0.5.0] - 2026-12-11`).

- [ ] **Step 2: Run full unit, example, and conformance tests**

Run:
```bash
cmake -S . -B build -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_EXAMPLES=ON -DOASCPP_BUILD_CONFORMANCE_TESTS=ON -DOASCPP_ENABLE_WARNINGS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```
Expected: Zero compiler warnings; 100% pass rate across all targets.

- [ ] **Step 3: Run ASan + UBSan verification**

Run:
```bash
cmake -S . -B build-asan -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_EXAMPLES=ON -DOASCPP_ENABLE_WARNINGS=ON -DOASCPP_ENABLE_SANITIZERS=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
rm -rf build-asan
```
Expected: Zero sanitizer errors or leaks.

- [ ] **Step 4: Commit**

```bash
git add CMakeLists.txt include/oascpp/version.hpp README.md CHANGELOG.md
git commit -m "chore: bump version to 0.5.0 and document OpenAPI 3.1 AST, YAML adapter, and full Bindings"
```
