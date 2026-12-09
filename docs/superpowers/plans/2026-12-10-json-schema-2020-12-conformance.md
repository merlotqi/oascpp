# JSON Schema 2020-12 Full Conformance Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Achieve 100% conformance on the official JSON Schema Draft 2020-12 required test suite while upgrading `oascpp` with multi-document URI resolution, `$dynamicRef` dynamic scope, a transactional generic annotation engine, Standard Output Format (`flag`/`basic`/`detailed`), opt-in `std_regex`/`formats` headers, and hot-path hardening.

**Architecture:** Extend `CompiledSchema`'s flat Structure-of-Arrays (SoA) graph with `DocumentRef` (multi-document indexing) and `SchemaResource` (`$id` / `$anchor` / `$dynamicAnchor` tables). Upgrade `ValidationRun` with lazy `ErrorPath` materialization, a `ResourceId` dynamic-scope stack, and a flat `std::vector<Annotation>` log with `O(1)` checkpoint rollback that powers both `unevaluatedProperties`/`unevaluatedItems` and `EvaluationResult` (`flag`/`basic`/`detailed` Standard Output Format) without coupling `oascpp/error.hpp` to schema types.

**Tech Stack:** C++17 (zero third-party core dependencies, core free of `<regex>`/`<iostream>`/`<sstream>`), CMake 3.16+, GoogleTest v1.16.0, optional `nlohmann/json` for the conformance runner, `json-schema-org/JSON-Schema-Test-Suite` (`draft2020-12`).

**Design Spec:** `docs/superpowers/specs/2026-12-10-json-schema-2020-12-conformance-design.md`

---

## File Map

### Created Files
- `include/oascpp/schema/registry.hpp` — `SchemaRegistry`, `DocumentLoader`
- `include/oascpp/schema/output.hpp` — `OutputFormat`, `AnnotationValue`, `Annotation`, `OutputNode`, `EvaluationResult`
- `include/oascpp/schema/std_regex.hpp` — opt-in `<regex>` `make_std_regex_matcher()`
- `include/oascpp/schema/formats.hpp` — opt-in pure C++17 `make_default_format_checker()`
- `src/schema/registry.cpp` — `SchemaRegistry` implementation
- `src/schema/detail/uri.hpp`, `src/schema/detail/uri.cpp` — RFC 3986 URI parser, resolver, percent-decoder
- `src/schema/detail/compiler_resources.cpp` — `$id` resource discovery, `$anchor`/`$dynamicAnchor`, `$vocabulary`
- `src/schema/detail/validator_unevaluated.cpp` — `unevaluatedProperties`, `unevaluatedItems`, annotation queries
- `src/schema/detail/validator_output.cpp` — `basic` and `detailed` Standard Output Format builder
- `tests/test_uri.cpp` — RFC 3986 URI unit tests
- `tests/test_schema_2020_12.cpp` — 2020-12 conformance unit tests (`$id`, registry, `$dynamicRef`, annotations, `unevaluated*`, output format, `$vocabulary`)
- `tests/test_formats_regex.cpp` — `std_regex.hpp` and `formats.hpp` unit tests
- `tests/conformance_runner.cpp` — official JSON Schema 2020-12 Test Suite driver

### Modified Files
- `CMakeLists.txt` — add new `.cpp` sources, `OASCPP_ENABLE_WARNINGS`, `OASCPP_BUILD_CONFORMANCE_TESTS`, `OASCPP_CONFORMANCE_SUITE_DIR`
- `tests/CMakeLists.txt` — add new test `.cpp` files and optional `oascpp_conformance_tests` target
- `include/oascpp/schema/compiled_schema.hpp` — `DocumentRef`, `ResourceId`, `SchemaResource`, `AnnotationEntry`, `VocabularyMask`, multi-document storage
- `include/oascpp/schema/compiler.hpp` — `CompileOptions` (`registry`, `document_loader`, `base_uri`), resource & vocabulary helpers
- `include/oascpp/schema/dialect.hpp` — `Dialect::auto_detect`, vocabulary bitmask constants
- `include/oascpp/schema/validator.hpp` — `ValidationOptions` (`format_assertion`, `output_format`), `Validator::evaluate()`, `schema::evaluate()`
- `include/oascpp/schema/schema.hpp` — re-export `registry.hpp` and `output.hpp`, `Schema::evaluate()`
- `src/schema/schema.cpp` — implement `Schema::evaluate()`
- `src/schema/compiler.cpp`, `src/schema/detail/compiler_keyword_core.cpp`, `src/schema/detail/compiler_keyword_object_composition.cpp`, `src/schema/detail/compiler_keyword_string_array.cpp`, `src/schema/detail/compiler_references.cpp`, `src/schema/detail/compiler_storage.cpp`
- `src/schema/detail/validation_run.hpp`, `src/schema/validator.cpp`, `src/schema/detail/validator_helpers.cpp`, `src/schema/detail/validator_composition.cpp`, `src/schema/detail/validator_number_string_array.cpp`, `src/schema/detail/validator_object.cpp`

---

### Task 1: Build Warning Hardening & Lazy `ErrorPath` Materialization

**Files:**
- Modify: `CMakeLists.txt:29-39`
- Modify: `src/schema/detail/validation_run.hpp:38-45`
- Modify: `src/schema/validator.cpp:11-27,63-102`
- Modify: `src/schema/detail/validator_helpers.cpp:150-170`
- Test: `tests/test_schema.cpp`

- [ ] **Step 1: Enable strict warnings on the `oascpp` core target in `CMakeLists.txt`**

Add `OASCPP_ENABLE_WARNINGS` right after `target_include_directories` in `CMakeLists.txt`:

```cmake
option(OASCPP_ENABLE_WARNINGS "Enable strict compiler warnings" ON)
if(OASCPP_ENABLE_WARNINGS)
  if(MSVC)
    target_compile_options(oascpp PRIVATE /W4)
  else()
    target_compile_options(oascpp PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()
```

- [ ] **Step 2: Build and verify zero existing warnings**

Run: `cmake --build build`
Expected: Builds cleanly with zero warnings.

- [ ] **Step 3: Replace eager `schema_paths_` with lazy `schema_stack_` in `ValidationRun`**

In `src/schema/detail/validation_run.hpp`, replace `std::vector<ErrorPath> schema_paths_;` with:

```cpp
  [[nodiscard]] static ErrorPath make_schema_path(std::string_view pointer);
  std::vector<SchemaId> schema_stack_;
```

In `src/schema/validator.cpp`, move `make_schema_path` to `ValidationRun::make_schema_path` and update `ValidationRun::check()`:

```cpp
ErrorPath ValidationRun::make_schema_path(std::string_view pointer) {
  ErrorPath path;
  std::size_t position = 0;
  while (position < pointer.size()) {
    if (pointer[position] != '/') {
      break;
    }
    const std::size_t start = position + 1;
    const std::size_t end = pointer.find('/', start);
    path.push_key(oascpp::unescape_pointer_token(
        pointer.substr(start, end == std::string_view::npos ? pointer.size() - start : end - start)));
    position = end == std::string_view::npos ? pointer.size() : end;
  }
  return path;
}
```

In `ValidationRun::check()`, push/pop `id` onto `schema_stack_` instead of calling `make_schema_path(...)` on every entry.

In `src/schema/detail/validator_helpers.cpp`, update `ValidationRun::add()`:

```cpp
  if (!schema_stack_.empty()) {
    const SchemaNode& current_node = schema_.node(schema_stack_.back());
    error.schema_path = make_schema_path(schema_.schema_path(current_node));
    const std::string_view keyword = keyword_for_error(code);
    if (!keyword.empty()) {
      error.schema_path.push_key(keyword);
    }
  }
```

- [ ] **Step 4: Build and run full existing test suite**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/schema/detail/validation_run.hpp src/schema/validator.cpp src/schema/detail/validator_helpers.cpp
git commit -m "perf(schema): materialize schema ErrorPath lazily and enable core warnings"
```

---

### Task 2: RFC 3986 URI Parser, Resolver & Percent-Decoder

**Files:**
- Create: `src/schema/detail/uri.hpp`
- Create: `src/schema/detail/uri.cpp`
- Create: `tests/test_uri.cpp`
- Modify: `CMakeLists.txt` (add `src/schema/detail/uri.cpp`)
- Modify: `tests/CMakeLists.txt` (add `test_uri.cpp`)

- [ ] **Step 1: Write failing unit tests in `tests/test_uri.cpp`**

Create `tests/test_uri.cpp` covering RFC 3986 resolution, dot-segment removal, canonical URI stripping, and percent-decoding:

```cpp
#include <gtest/gtest.h>

#include "../src/schema/detail/uri.hpp"

namespace {

using oascpp::schema::detail::ParsedUri;
using oascpp::schema::detail::canonical_uri;
using oascpp::schema::detail::parse_uri;
using oascpp::schema::detail::percent_decode;
using oascpp::schema::detail::resolve_uri;

TEST(OascppUri, parses_full_uri) {
  const ParsedUri u = parse_uri("https://example.com:8080/a/b?q=1#frag");
  EXPECT_EQ(u.scheme, "https");
  EXPECT_TRUE(u.has_authority);
  EXPECT_EQ(u.authority, "example.com:8080");
  EXPECT_EQ(u.path, "/a/b");
  EXPECT_TRUE(u.has_query);
  EXPECT_EQ(u.query, "q=1");
  EXPECT_TRUE(u.has_fragment);
  EXPECT_EQ(u.fragment, "frag");
}

TEST(OascppUri, resolves_relative_references_per_rfc3986) {
  const std::string_view base = "http://a/b/c/d;p?q";
  EXPECT_EQ(resolve_uri(base, "g"), "http://a/b/c/g");
  EXPECT_EQ(resolve_uri(base, "./g"), "http://a/b/c/g");
  EXPECT_EQ(resolve_uri(base, "/g"), "http://a/g");
  EXPECT_EQ(resolve_uri(base, "//g"), "http://g");
  EXPECT_EQ(resolve_uri(base, "?y"), "http://a/b/c/d;p?y");
  EXPECT_EQ(resolve_uri(base, "#s"), "http://a/b/c/d;p?q#s");
  EXPECT_EQ(resolve_uri(base, "../g"), "http://a/b/g");
  EXPECT_EQ(resolve_uri(base, "../../g"), "http://a/g");
  EXPECT_EQ(resolve_uri(base, "../../../g"), "http://a/g");
  EXPECT_EQ(resolve_uri(base, ""), "http://a/b/c/d;p?q");
}

TEST(OascppUri, strips_fragment_for_canonical_uri) {
  EXPECT_EQ(canonical_uri("https://example.com/root.json#"), "https://example.com/root.json");
  EXPECT_EQ(canonical_uri("https://example.com/root.json#/$defs/foo"), "https://example.com/root.json");
}

TEST(OascppUri, percent_decodes_json_pointer_tokens) {
  EXPECT_EQ(percent_decode("hello%20world%25%2F"), "hello world%/");
  EXPECT_EQ(percent_decode("%7E0"), "~0");
}

}  // namespace
```

- [ ] **Step 2: Register `uri.cpp` in `CMakeLists.txt` and `test_uri.cpp` in `tests/CMakeLists.txt`, then build to confirm failure**

Run: `cmake --build build`
Expected: FAIL because `src/schema/detail/uri.hpp` does not exist yet.

- [ ] **Step 3: Implement `src/schema/detail/uri.hpp` and `src/schema/detail/uri.cpp`**

Create `src/schema/detail/uri.hpp`:

```cpp
#pragma once

#include <string>
#include <string_view>

namespace oascpp::schema::detail {

struct ParsedUri {
  std::string scheme;
  std::string authority;
  std::string path;
  std::string query;
  std::string fragment;
  bool has_authority = false;
  bool has_query = false;
  bool has_fragment = false;
};

[[nodiscard]] ParsedUri parse_uri(std::string_view input);
[[nodiscard]] std::string remove_dot_segments(std::string_view path);
[[nodiscard]] std::string resolve_uri(std::string_view base, std::string_view reference);
[[nodiscard]] std::string canonical_uri(std::string_view uri);
[[nodiscard]] std::string_view uri_fragment(std::string_view uri) noexcept;
[[nodiscard]] bool has_uri_fragment(std::string_view uri) noexcept;
[[nodiscard]] std::string percent_decode(std::string_view input);

}  // namespace oascpp::schema::detail
```

Implement RFC 3986 Section 5.2.2 (`resolve_uri`), Section 5.2.3 (`merge_paths`), Section 5.2.4 (`remove_dot_segments`), `canonical_uri`, `uri_fragment`, `has_uri_fragment`, and `percent_decode` in `src/schema/detail/uri.cpp` with zero external dependencies.

- [ ] **Step 4: Build and run `OascppUri` tests**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="OascppUri.*"`
Expected: All 4 `OascppUri` tests PASS.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt tests/CMakeLists.txt src/schema/detail/uri.hpp src/schema/detail/uri.cpp tests/test_uri.cpp
git commit -m "feat(schema): add RFC 3986 URI parser, resolver, and percent-decoder"
```

---

### Task 3: Multi-Document `CompiledSchema`, `SchemaRegistry`, and `DocumentLoader`

**Files:**
- Create: `include/oascpp/schema/registry.hpp`
- Create: `src/schema/registry.cpp`
- Modify: `CMakeLists.txt` (add `src/schema/registry.cpp`)
- Modify: `include/oascpp/schema/compiled_schema.hpp`
- Modify: `include/oascpp/schema/compiler.hpp`
- Modify: `include/oascpp/schema/schema.hpp`
- Modify: `src/schema/compiler.cpp`
- Modify: `src/schema/detail/compiler_keyword_object_composition.cpp`
- Create: `tests/test_schema_2020_12.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_schema_2020_12.cpp`)

- [ ] **Step 1: Write failing test for `SchemaRegistry` in `tests/test_schema_2020_12.cpp`**

```cpp
#include <gtest/gtest.h>

#include <memory>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(Oascpp202012, registry_stores_and_finds_documents_by_canonical_uri) {
  js::SchemaRegistry registry;
  auto doc = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({{"type", "string"}})));
  ASSERT_TRUE(registry.add("https://example.com/types/str.json#", doc).has_value());
  EXPECT_TRUE(registry.contains("https://example.com/types/str.json"));
  EXPECT_EQ(registry.find("https://example.com/types/str.json"), doc);
  EXPECT_EQ(registry.find("https://example.com/missing.json"), nullptr);
}

}  // namespace
```

- [ ] **Step 2: Run build to confirm failure**

Run: `cmake --build build`
Expected: FAIL (`SchemaRegistry` not defined).

- [ ] **Step 3: Add `DocumentRef`, `ResourceId`, `SchemaResource`, and multi-document storage to `compiled_schema.hpp`**

In `include/oascpp/schema/compiled_schema.hpp`:
- Add:
  ```cpp
  using ResourceId = std::uint32_t;
  inline constexpr ResourceId no_resource = static_cast<ResourceId>(-1);

  struct DocumentRef {
    std::uint32_t doc_index = 0;
    std::uint32_t node_index = 0;
  };

  struct SchemaResource {
    ResourceId id = 0;
    std::uint32_t doc_index = 0;
    std::uint32_t root_node_index = 0;
    std::uint32_t uri_off = 0;
    std::uint32_t uri_len = 0;
    SchemaRun anchors;
    SchemaRun dynamic_anchors;
  };
  ```
- Update `SchemaNode`:
  - `DocumentRef source;` (replacing `std::uint32_t source = 0;`)
  - `ResourceId resource_id = 0;`
  - `DocumentRef const_value;` (replacing `std::uint32_t const_value = 0;`)
  - `std::uint32_t dynamic_anchor_off = 0; std::uint32_t dynamic_anchor_len = 0;`
  - Add `schema_flag_dynamic_dispatch = 1u << 1` to `SchemaFlags`.
- Update `CompiledSchema`:
  - `std::vector<const ParsedDocument*> documents_;` (index `0` is root)
  - `std::vector<std::shared_ptr<const ParsedDocument>> owned_external_documents_;`
  - `std::vector<SchemaResource> resources_;`
  - `std::vector<DocumentRef> values_;` (replacing `std::vector<std::uint32_t> values_;`)
  - Add accessors: `resource(ResourceId)`, `resource_count()`, `resource_uri(const SchemaResource&)`, `value_view(DocumentRef)`, and keep `document()` returning `*documents_[0]` (or empty static document when empty) for backward compatibility.

- [ ] **Step 4: Create `include/oascpp/schema/registry.hpp` and `src/schema/registry.cpp`**

`include/oascpp/schema/registry.hpp`:

```cpp
#pragma once

#include <functional>
#include <memory>
#include <oascpp/result.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <unordered_map>

namespace oascpp::schema {

using DocumentLoader =
    std::function<Result<std::shared_ptr<const ParsedDocument>>(std::string_view canonical_uri)>;

class SchemaRegistry {
 public:
  Result<void> add(std::string_view uri, std::shared_ptr<const ParsedDocument> document);

  [[nodiscard]] std::shared_ptr<const ParsedDocument> find(std::string_view canonical_uri) const;
  [[nodiscard]] bool contains(std::string_view canonical_uri) const;

 private:
  std::unordered_map<std::string, std::shared_ptr<const ParsedDocument>> documents_;
};

}  // namespace oascpp::schema
```

Implement `src/schema/registry.cpp` using `detail::canonical_uri(uri)` (rejecting empty URI or null document with `ErrorCode::invalid_value`), update `CompileOptions` in `compiler.hpp` with `registry`, `document_loader`, and `base_uri`, include `<oascpp/schema/registry.hpp>` in `schema.hpp`, and update `compiler.cpp` / `compiler_keyword_object_composition.cpp` for `DocumentRef`.

- [ ] **Step 5: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 6: Commit**

```bash
git add CMakeLists.txt tests/CMakeLists.txt include/oascpp/schema/registry.hpp src/schema/registry.cpp include/oascpp/schema/compiled_schema.hpp include/oascpp/schema/compiler.hpp include/oascpp/schema/schema.hpp src/schema/compiler.cpp src/schema/detail/compiler_keyword_object_composition.cpp tests/test_schema_2020_12.cpp
git commit -m "feat(schema): add multi-document CompiledSchema, SchemaRegistry, and DocumentLoader"
```

---

### Task 4: `$id` Resource Discovery, Cross-Document `$ref`, and `$anchor`

**Files:**
- Create: `src/schema/detail/compiler_resources.cpp`
- Modify: `CMakeLists.txt` (add `src/schema/detail/compiler_resources.cpp`)
- Modify: `include/oascpp/schema/compiler.hpp`
- Modify: `src/schema/compiler.cpp`
- Modify: `src/schema/detail/compiler_references.cpp`
- Test: `tests/test_schema_2020_12.cpp`

- [ ] **Step 1: Write failing tests for embedded `$id`, `$anchor`, `SchemaRegistry`, and `DocumentLoader`**

Add to `tests/test_schema_2020_12.cpp`:

```cpp
TEST(Oascpp202012, resolves_embedded_id_and_relative_ref) {
  const auto doc = make_document(Json::object({
      {"$id", "https://example.com/root.json"},
      {"$defs", Json::object({
          {"inner", Json::object({
              {"$id", "nested/item.json"},
              {"type", "integer"},
              {"minimum", 10},
          })},
      })},
      {"$ref", "nested/item.json"},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value()) << schema.error().message;
  EXPECT_TRUE(schema.value().validate(make_document(Json(12)).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json(5)).root()).ok());
}

TEST(Oascpp202012, resolves_external_ref_via_registry_and_loader) {
  js::SchemaRegistry registry;
  auto ext = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$defs", Json::object({{"pos", Json::object({{"type", "integer"}, {"minimum", 1}})}})},
  })));
  ASSERT_TRUE(registry.add("https://example.com/common.json", ext).has_value());

  js::CompileOptions options;
  options.registry = &registry;
  options.document_loader = [](std::string_view uri) -> oascpp::Result<std::shared_ptr<const oascpp::ParsedDocument>> {
    if (uri == "https://example.com/dynamic.json") {
      return std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({{"type", "string"}})));
    }
    return oascpp::Error{oascpp::ErrorCode::unresolved_reference, "not found"};
  };

  const auto root = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
          {"id", Json::object({{"$ref", "https://example.com/common.json#/$defs/pos"}})},
          {"name", Json::object({{"$ref", "https://example.com/dynamic.json"}})},
      })},
  }));
  const auto schema = js::Schema::compile(root, options);
  ASSERT_TRUE(schema.has_value()) << schema.error().message;
  EXPECT_TRUE(schema.value().validate(make_document(Json::object({{"id", 1}, {"name", "a"}})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::object({{"id", 0}, {"name", "a"}})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::object({{"id", 1}, {"name", 42}})).root()).ok());
}
```

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="Oascpp202012.*"`
Expected: FAIL (`external references are not supported yet`).

- [ ] **Step 3: Implement `src/schema/detail/compiler_resources.cpp` and update `compiler.cpp` & `compiler_references.cpp`**

Key changes:
- Memoize compiled nodes by `DocumentRef` key (`(static_cast<std::uint64_t>(doc_index) << 32) | node_index`) instead of single `std::uint32_t`.
- Track per-document `source_locations_` (`std::vector<std::vector<SourceLocation>>`).
- Implement `discover_resources(std::uint32_t doc_index, ValueView root, std::string_view base_uri)`:
  - Walks only schema-valued keywords (`$defs`, `definitions`, `properties`, `patternProperties`, `additionalProperties`, `items`, `prefixItems`, `contains`, `allOf`, `anyOf`, `oneOf`, `not`, `if`, `then`, `else`, `dependentSchemas`, `propertyNames`, `unevaluatedProperties`, `unevaluatedItems`, `contentSchema`), skipping `enum`/`const`/`default`/`examples`.
  - Creates a `SchemaResource` whenever a schema object defines a string `$id`, resolving it against the enclosing resource's `base_uri` via `detail::resolve_uri`.
  - Indexes `$anchor` and `$dynamicAnchor` locally per `SchemaResource` (storing `DocumentRef`), and maps each `DocumentRef` to its owning `ResourceId`.
- Update `resolve_reference(std::string_view ref, ResourceId current_resource)`:
  - Resolve `ref` against `current_resource`'s canonical URI via `detail::resolve_uri`.
  - Split into `target_base = canonical_uri(resolved)` and `fragment = uri_fragment(resolved)`.
  - Locate `target_resource`: check already-discovered resources by `target_base`; if absent, check `options_.registry`, then `options_.document_loader` (adding loaded document to `schema_.documents_` + `schema_.owned_external_documents_` and running `discover_resources` on it).
  - Resolve `fragment`: empty -> resource root; starts with `/` -> percent-decode each token then `unescape_pointer_token` and descend from resource root; otherwise look up resource-local `$anchor` / `$dynamicAnchor`.
  - Compile target with `compile_schema(target_doc_index, target_view)`.

- [ ] **Step 4: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt include/oascpp/schema/compiler.hpp src/schema/compiler.cpp src/schema/detail/compiler_resources.cpp src/schema/detail/compiler_references.cpp tests/test_schema_2020_12.cpp
git commit -m "feat(schema): implement $id resource discovery, $anchor, and external $ref resolution"
```

---

### Task 5: `$dynamicAnchor` and Runtime `$dynamicRef` Dynamic Scope

**Files:**
- Modify: `src/schema/detail/compiler_keyword_core.cpp`
- Modify: `src/schema/detail/compiler_references.cpp`
- Modify: `src/schema/detail/compiler_resources.cpp`
- Modify: `src/schema/detail/validation_run.hpp`
- Modify: `src/schema/validator.cpp`
- Test: `tests/test_schema_2020_12.cpp`

- [ ] **Step 1: Write failing tests for `$dynamicRef` dynamic scope & fallback**

Add to `tests/test_schema_2020_12.cpp`:

```cpp
TEST(Oascpp202012, resolves_dynamic_ref_from_outermost_dynamic_scope) {
  const auto doc = make_document(Json::object({
      {"$id", "https://example.com/extended-list.json"},
      {"$defs", Json::object({
          {"meta", Json::object({
              {"$dynamicAnchor", "item"},
              {"type", "string"},
          })},
          {"base-list", Json::object({
              {"$id", "https://example.com/base-list.json"},
              {"type", "array"},
              {"items", Json::object({{"$dynamicRef", "#item"}})},
              {"$defs", Json::object({
                  {"default-item", Json::object({
                      {"$dynamicAnchor", "item"},
                      {"type", "integer"},
                  })},
              })},
          })},
      })},
      {"$ref", "https://example.com/base-list.json"},
  }));

  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value()) << schema.error().message;

  const auto strings = make_document(Json::array({"a", "b"}));
  const auto ints = make_document(Json::array({1, 2}));
  EXPECT_TRUE(schema.value().validate(strings.root()).ok());
  EXPECT_FALSE(schema.value().validate(ints.root()).ok());
}
```

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="Oascpp202012.resolves_dynamic_ref*"`
Expected: FAIL (`incomplete` / fails because `$dynamicRef` is not dynamically dispatched yet).

- [ ] **Step 3: Compile `$dynamicAnchor` tables onto `SchemaResource` and wire `$dynamicRef` in `SchemaCompiler` & `ValidationRun`**

- In `compiler_resources.cpp` / `compiler.cpp`: finalize `SchemaResource::dynamic_anchors` into `CompiledSchema::members_` (mapping anchor name -> compiled `SchemaId` for every `$dynamicAnchor` in resources reached during compilation).
- In `compiler_keyword_core.cpp`: when reading `$dynamicRef`, resolve target resource and fragment; if the target resource defines a matching `$dynamicAnchor`, set `node.flags |= schema_flag_dynamic_dispatch` and store `node.dynamic_anchor_off` / `node.dynamic_anchor_len` alongside `node.dynamic_ref` (fallback `SchemaId`).
- In `validation_run.hpp`: add `std::vector<ResourceId> dynamic_scope_;` and `[[nodiscard]] SchemaId resolve_dynamic_ref(const SchemaNode& node) const;`.
- In `validator.cpp`:
  - Push `node.resource_id` onto `dynamic_scope_` when entering `check()` if `dynamic_scope_.empty() || dynamic_scope_.back() != node.resource_id` (pop on exit).
  - In `check_node()`: replace `result_.mark_incomplete()` for `Keyword::dynamic_ref` with `ok = check(resolve_dynamic_ref(node), instance, path) && ok;`.
  - Implement `resolve_dynamic_ref`: if `(node.flags & schema_flag_dynamic_dispatch) != 0`, iterate `dynamic_scope_` from index `0` to `size() - 1` looking up `dynamic_anchor` in `schema_.resource(rid).dynamic_anchors`; return first match or fallback `node.dynamic_ref`.

- [ ] **Step 4: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add src/schema/detail/compiler_keyword_core.cpp src/schema/detail/compiler_references.cpp src/schema/detail/compiler_resources.cpp src/schema/detail/validation_run.hpp src/schema/validator.cpp tests/test_schema_2020_12.cpp
git commit -m "feat(schema): implement $dynamicAnchor and runtime $dynamicRef dynamic scope"
```

---

### Task 6: Generic Transactional Annotation Engine, `EvaluationResult`, and `OutputFormat`

**Files:**
- Create: `include/oascpp/schema/output.hpp`
- Create: `src/schema/detail/validator_output.cpp`
- Modify: `CMakeLists.txt` (add `src/schema/detail/validator_output.cpp`)
- Modify: `include/oascpp/schema/compiled_schema.hpp` (add `AnnotationEntry`, `SchemaNode::annotations`, `has_unevaluated_keywords_`)
- Modify: `include/oascpp/schema/validator.hpp` (`OutputFormat` in `ValidationOptions`, `Validator::evaluate()`, `schema::evaluate()`)
- Modify: `include/oascpp/schema/schema.hpp`, `src/schema/schema.cpp` (`Schema::evaluate()`)
- Modify: `src/schema/compiler.cpp`, `src/schema/detail/compiler_keyword_object_composition.cpp` (collect metadata/content keywords as `AnnotationEntry`)
- Modify: `src/schema/detail/validation_run.hpp`, `src/schema/validator.cpp`, `src/schema/detail/validator_composition.cpp`, `src/schema/detail/validator_object.cpp`, `src/schema/detail/validator_number_string_array.cpp`
- Test: `tests/test_schema_2020_12.cpp`

- [ ] **Step 1: Write failing tests for transactional annotations and `OutputFormat::basic` / `detailed`**

Add to `tests/test_schema_2020_12.cpp`:

```cpp
TEST(Oascpp202012, collects_metadata_annotations_and_rolls_back_failed_branches) {
  const auto doc = make_document(Json::object({
      {"title", "Root"},
      {"anyOf", Json::array({
          Json::object({{"type", "integer"}, {"default", 1}}),
          Json::object({{"type", "string"}, {"default", "hello"}}),
      })},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  js::ValidationOptions opts;
  opts.output_format = js::OutputFormat::basic;
  const auto eval = schema.value().evaluate(make_document(Json("world")).root(), opts);
  ASSERT_TRUE(eval.ok());

  bool saw_root_title = false;
  bool saw_string_default = false;
  bool saw_int_default = false;
  for (const auto& ann : eval.annotations) {
    if (ann.keyword == "title") {
      saw_root_title = true;
    } else if (ann.keyword == "default") {
      const auto ref = std::get<js::DocumentRef>(ann.value.data);
      const auto view = schema.value().compiled().value_view(ref);
      if (view.is_string() && view.as_string() == "hello") saw_string_default = true;
      if (view.is_integer()) saw_int_default = true;
    }
  }
  EXPECT_TRUE(saw_root_title);
  EXPECT_TRUE(saw_string_default);
  EXPECT_FALSE(saw_int_default);
}

TEST(Oascpp202012, builds_detailed_output_tree) {
  const auto doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({{"name", Json::object({{"type", "string"}, {"title", "Name"}})}})},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  js::ValidationOptions opts;
  opts.output_format = js::OutputFormat::detailed;
  const auto eval = schema.value().evaluate(make_document(Json::object({{"name", "pet"}})).root(), opts);
  ASSERT_TRUE(eval.ok());
  ASSERT_TRUE(eval.output.has_value());
  EXPECT_TRUE(eval.output->valid);
}
```

- [ ] **Step 2: Run build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`OutputFormat`, `evaluate` not defined).

- [ ] **Step 3: Create `include/oascpp/schema/output.hpp` and `src/schema/detail/validator_output.cpp`**

Define `OutputFormat`, `AnnotationValue`, `Annotation`, `OutputNode`, and `EvaluationResult` (with `ok()`, `complete()`, `errors()`, `error_count()`, `first_error()`, `validation`, `annotations`, `output`) in `include/oascpp/schema/output.hpp`.

- [ ] **Step 4: Wire transactional `annotations_` log, rollback checkpoints, and `anyOf` full-branch evaluation**

- In `SchemaCompiler`: record metadata/content keywords (`title`, `description`, `default`, `deprecated`, `readOnly`, `writeOnly`, `examples`, `contentEncoding`, `contentMediaType`, `contentSchema`) into `CompiledSchema::annotations_pool_` and set `schema_.has_unevaluated_keywords_ = true` whenever `unevaluatedProperties` or `unevaluatedItems` is compiled.
- In `ValidationRun`:
  - Add `std::vector<Annotation> annotations_;` and `bool collect_annotations() const noexcept` (`options_.output_format != OutputFormat::flag || schema_.has_unevaluated_keywords()`).
  - In `check()`: record `checkpoint = annotations_.size()`; if `!ok`, `annotations_.resize(checkpoint)`.
  - In `check_composition()`:
    - `anyOf`: evaluate **all** branches (remove early `break;`), each with its own checkpoint so every passing branch keeps its annotations and every failing branch rolls back.
    - `oneOf`: evaluate all branches with per-branch checkpoints; if `matched != 1`, roll back all to `one_of_checkpoint`.
    - `not`: always roll back to `not_checkpoint`.
    - `if`/`then`/`else`: keep `if`'s annotations when `if` passes; roll back `if`'s annotations when `if` fails before evaluating `else`.
  - In `check_object()` / `check_array()` / `check_string()`: emit annotations for `properties`, `patternProperties`, `additionalProperties`, `prefixItems`, `items`, `contains`, `format`, and metadata `AnnotationEntry` items when `collect_annotations()` is true.
  - Add `EvaluationResult ValidationRun::execute_evaluate(ValueView instance)` and wire `Validator::evaluate()`, `schema::evaluate()`, and `Schema::evaluate()`.

- [ ] **Step 5: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 6: Commit**

```bash
git add CMakeLists.txt include/oascpp/schema/output.hpp include/oascpp/schema/compiled_schema.hpp include/oascpp/schema/validator.hpp include/oascpp/schema/schema.hpp src/schema/schema.cpp src/schema/compiler.cpp src/schema/detail/compiler_keyword_object_composition.cpp src/schema/detail/validation_run.hpp src/schema/validator.cpp src/schema/detail/validator_composition.cpp src/schema/detail/validator_object.cpp src/schema/detail/validator_number_string_array.cpp src/schema/detail/validator_output.cpp tests/test_schema_2020_12.cpp
git commit -m "feat(schema): add transactional annotation engine and Standard Output Format"
```

---

### Task 7: `unevaluatedProperties` and `unevaluatedItems`

**Files:**
- Create: `src/schema/detail/validator_unevaluated.cpp`
- Modify: `CMakeLists.txt` (add `src/schema/detail/validator_unevaluated.cpp`)
- Modify: `src/schema/detail/validation_run.hpp`
- Modify: `src/schema/validator.cpp` (`check_node` ordering)
- Modify: `src/schema/detail/validator_object.cpp` (remove `mark_incomplete()` for `unevaluatedProperties`)
- Modify: `src/schema/detail/validator_number_string_array.cpp` (remove `mark_incomplete()` for `unevaluatedItems`)
- Test: `tests/test_schema_2020_12.cpp`

- [ ] **Step 1: Write failing tests for `unevaluatedProperties` and `unevaluatedItems` across `allOf`/`anyOf`/`$ref`/`contains`**

Add to `tests/test_schema_2020_12.cpp`:

```cpp
TEST(Oascpp202012, enforces_unevaluated_properties_across_allof_and_anyof) {
  const auto doc = make_document(Json::object({
      {"allOf", Json::array({
          Json::object({{"properties", Json::object({{"a", Json::object({{"type", "integer"}})}})}}),
      })},
      {"anyOf", Json::array({
          Json::object({{"properties", Json::object({{"b", Json::object({{"type", "string"}})}})}}),
          Json::object({{"properties", Json::object({{"c", Json::object({{"type", "boolean"}})}})}}),
      })},
      {"unevaluatedProperties", false},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  EXPECT_TRUE(schema.value().validate(make_document(Json::object({{"a", 1}, {"b", "ok"}, {"c", true}})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::object({{"a", 1}, {"b", "ok"}, {"extra", 9}})).root()).ok());
}

TEST(Oascpp202012, enforces_unevaluated_items_with_prefix_items_and_contains) {
  const auto doc = make_document(Json::object({
      {"prefixItems", Json::array({Json::object({{"type", "string"}})})},
      {"contains", Json::object({{"const", "special"}})},
      {"unevaluatedItems", false},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  EXPECT_TRUE(schema.value().validate(make_document(Json::array({"first", "special"})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::array({"first", "special", "extra"})).root()).ok());
}
```

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="Oascpp202012.enforces_unevaluated*"`
Expected: FAIL (`incomplete`).

- [ ] **Step 3: Implement `src/schema/detail/validator_unevaluated.cpp` and wire into `ValidationRun::check_node`**

- In `ValidationRun::check_node`: capture `const std::size_t node_checkpoint = annotations_.size();`, execute `$ref`, `$dynamicRef`, `type`, `check_number`, `check_string`, `check_array`, `check_object`, `check_composition`, `check_values`, and **last** invoke `check_unevaluated(node, instance, path, node_checkpoint)`.
- In `validator_unevaluated.cpp`:
  - `check_unevaluated_properties`: if `instance.is_object()` and `has_keyword(node.present, Keyword::unevaluated_properties)`:
    - Scan `annotations_[node_checkpoint .. end]` for `instance_index == instance.index()`.
    - Collect evaluated property names from `properties`, `patternProperties`, `additionalProperties`, and `unevaluatedProperties` annotations.
    - For each member of `instance` not in the evaluated set, validate via `check_member(node.unevaluated_properties, member, name, path)`; record evaluated names as a new `unevaluatedProperties` annotation.
  - `check_unevaluated_items`: if `instance.is_array()` and `has_keyword(node.present, Keyword::unevaluated_items)`:
    - Scan `annotations_[node_checkpoint .. end]` for `instance_index == instance.index()`.
    - If any `items` or `unevaluatedItems` annotation has `bool == true`, all items are evaluated.
    - Otherwise mark indices `0 .. prefix_max` (from `prefixItems`) and all indices in `contains` annotations as evaluated; validate all remaining indices against `node.unevaluated_items` via `check_element(...)` and emit `unevaluatedItems: true` annotation on success.
- Update any existing test in `tests/test_schema.cpp` that previously asserted `unevaluatedProperties`/`unevaluatedItems` were `incomplete` (verify what `tests/test_schema.cpp` checks and update accordingly).

- [ ] **Step 4: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/schema/detail/validation_run.hpp src/schema/validator.cpp src/schema/detail/validator_object.cpp src/schema/detail/validator_number_string_array.cpp src/schema/detail/validator_unevaluated.cpp tests/test_schema_2020_12.cpp tests/test_schema.cpp
git commit -m "feat(schema): implement unevaluatedProperties and unevaluatedItems via annotations"
```

---

### Task 8: `$schema` Auto-Detection, `$vocabulary`, `format` Annotation Semantics & `multipleOf` Precision

**Files:**
- Modify: `include/oascpp/schema/dialect.hpp` (`Dialect::auto_detect`, `VocabularyBit` flags)
- Modify: `include/oascpp/schema/compiled_schema.hpp` (`vocabularies_` bitmask)
- Modify: `include/oascpp/schema/validator.hpp` (`ValidationOptions::format_assertion`)
- Modify: `src/schema/compiler.cpp`, `src/schema/detail/compiler_resources.cpp` (`$schema` & `$vocabulary` resolution)
- Modify: `src/schema/detail/validator_number_string_array.cpp` (`format` annotation default, `minContains`/`maxContains` without `contains`)
- Modify: `src/schema/detail/validator_helpers.cpp` (`is_multiple_of` overflow & decimal scaling)
- Test: `tests/test_schema_2020_12.cpp`, `tests/test_schema.cpp`

- [ ] **Step 1: Write failing tests for `format` annotation default, `$vocabulary`, and `multipleOf` edge cases**

Add to `tests/test_schema_2020_12.cpp`:

```cpp
TEST(Oascpp202012, format_is_annotation_by_default_and_asserts_when_enabled) {
  const auto doc = make_document(Json::object({{"type", "string"}, {"format", "email"}}));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  const auto bad_email = make_document(Json("not-an-email"));
  EXPECT_TRUE(schema.value().validate(bad_email.root()).ok());

  js::ValidationOptions assert_opts;
  assert_opts.format_assertion = true;
  EXPECT_FALSE(schema.value().validate(bad_email.root(), assert_opts).complete());

  assert_opts.format_checker = [](std::string_view fmt, std::string_view val) {
    return fmt == "email" && val.find('@') != std::string_view::npos;
  };
  EXPECT_FALSE(schema.value().validate(bad_email.root(), assert_opts).ok());
  EXPECT_TRUE(schema.value().validate(make_document(Json("a@b.com")).root(), assert_opts).ok());
}

TEST(Oascpp202012, rejects_unknown_required_vocabulary_in_meta_schema) {
  js::SchemaRegistry registry;
  auto meta = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/custom-meta"},
      {"$vocabulary", Json::object({
          {"https://json-schema.org/draft/2020-12/vocab/core", true},
          {"https://example.com/vocab/unknown", true},
      })},
  })));
  ASSERT_TRUE(registry.add("https://example.com/custom-meta", meta).has_value());

  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  opts.registry = &registry;
  const auto root = make_document(Json::object({
      {"$schema", "https://example.com/custom-meta"},
      {"type", "string"},
  }));
  const auto compiled = js::Schema::compile(root, opts);
  EXPECT_FALSE(compiled.has_value());
  EXPECT_EQ(compiled.error().code, oascpp::ErrorCode::unsupported_dialect);
}

TEST(Oascpp202012, multiple_of_handles_small_decimals_and_large_doubles) {
  const auto dec_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 0.0001}})));
  ASSERT_TRUE(dec_schema.has_value());
  EXPECT_TRUE(dec_schema.value().validate(make_document(Json(0.0075)).root()).ok());
  EXPECT_FALSE(dec_schema.value().validate(make_document(Json(0.00751)).root()).ok());

  const auto big_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 0.123456789}})));
  ASSERT_TRUE(big_schema.has_value());
  EXPECT_FALSE(big_schema.value().validate(make_document(Json(1e308)).root()).ok());
}
```

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="Oascpp202012.*"`
Expected: FAIL (`format_assertion` / `auto_detect` not yet implemented).

- [ ] **Step 3: Implement `$schema` auto-detection, `$vocabulary` bitmask, `format_assertion`, and hardened `is_multiple_of`**

- Add `Dialect::auto_detect` and `enum VocabularyBit : std::uint16_t` (`vocab_core`, `vocab_applicator`, `vocab_unevaluated`, `vocab_validation`, `vocab_meta_data`, `vocab_format_annotation`, `vocab_format_assertion`, `vocab_content`) to `dialect.hpp`.
- In `SchemaCompiler`: inspect root `$schema`; resolve custom meta-schemas via `SchemaRegistry` / `DocumentLoader` to read `$vocabulary`; reject unknown vocabularies with value `true` using `ErrorCode::unsupported_dialect`; gate keyword compilation on active vocabulary bits.
- In `validator_number_string_array.cpp`:
  - Only assert `format` when `options_.format_assertion || (schema_.vocabularies() & vocab_format_assertion) != 0`; otherwise emit `format` annotation only.
  - Ensure `minContains`/`maxContains` are ignored when `Keyword::contains` is absent.
- In `validator_helpers.cpp`: improve `is_multiple_of` for decimal scaling (avoiding `inf` overflow on `1e308 / 0.123456789` and using `std::fmod` / scaled remainder check).
- Update any test in `tests/test_schema.cpp` that previously asserted `format` without `format_assertion = true` was `incomplete`.

- [ ] **Step 4: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/schema/dialect.hpp include/oascpp/schema/compiled_schema.hpp include/oascpp/schema/validator.hpp src/schema/compiler.cpp src/schema/detail/compiler_resources.cpp src/schema/detail/validator_number_string_array.cpp src/schema/detail/validator_helpers.cpp tests/test_schema_2020_12.cpp tests/test_schema.cpp
git commit -m "feat(schema): add $vocabulary, format-annotation default, and multipleOf hardening"
```

---

### Task 9: Opt-in `std_regex.hpp` and `formats.hpp` Headers

**Files:**
- Create: `include/oascpp/schema/std_regex.hpp`
- Create: `include/oascpp/schema/formats.hpp`
- Create: `tests/test_formats_regex.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_formats_regex.cpp`)

- [ ] **Step 1: Write failing tests in `tests/test_formats_regex.cpp`**

```cpp
#include <gtest/gtest.h>

#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/std_regex.hpp>

namespace {

namespace js = oascpp::schema;

TEST(OascppFormatsRegex, std_regex_matcher_matches_substrings) {
  const auto matcher = js::make_std_regex_matcher();
  EXPECT_TRUE(matcher("^[a-z]+$", "hello"));
  EXPECT_FALSE(matcher("^[a-z]+$", "Hello123"));
  EXPECT_TRUE(matcher("bar", "foobarbaz"));
}

TEST(OascppFormatsRegex, default_format_checker_validates_standard_formats) {
  const auto checker = js::make_default_format_checker();
  EXPECT_TRUE(checker("date", "2026-12-10"));
  EXPECT_FALSE(checker("date", "2026-02-30"));
  EXPECT_TRUE(checker("date-time", "2026-12-10T06:30:00Z"));
  EXPECT_FALSE(checker("date-time", "2026-12-10 06:30:00"));
  EXPECT_TRUE(checker("time", "06:30:00+08:00"));
  EXPECT_TRUE(checker("duration", "P3Y6M4DT12H30M5S"));
  EXPECT_FALSE(checker("duration", "P"));
  EXPECT_TRUE(checker("email", "user@example.com"));
  EXPECT_FALSE(checker("email", "not-an-email"));
  EXPECT_TRUE(checker("hostname", "example.com"));
  EXPECT_FALSE(checker("hostname", "-bad.example.com"));
  EXPECT_TRUE(checker("ipv4", "192.168.1.1"));
  EXPECT_FALSE(checker("ipv4", "999.1.1.1"));
  EXPECT_TRUE(checker("ipv6", "2001:db8::1"));
  EXPECT_FALSE(checker("ipv6", "2001:::1"));
  EXPECT_TRUE(checker("uuid", "550e8400-e29b-41d4-a716-446655440000"));
  EXPECT_FALSE(checker("uuid", "not-a-uuid"));
  EXPECT_TRUE(checker("uri", "https://example.com/a/b?c=1#d"));
  EXPECT_FALSE(checker("uri", "/relative/path"));
  EXPECT_TRUE(checker("uri-reference", "/relative/path"));
  EXPECT_TRUE(checker("json-pointer", "/foo/0/~1bar"));
  EXPECT_FALSE(checker("json-pointer", "no-leading-slash"));
  EXPECT_TRUE(checker("relative-json-pointer", "1/foo/0"));
  EXPECT_TRUE(checker("relative-json-pointer", "0#"));
  EXPECT_FALSE(checker("relative-json-pointer", "/foo"));
  EXPECT_TRUE(checker("unknown-custom-format", "anything"));
}

}  // namespace
```

- [ ] **Step 2: Register `test_formats_regex.cpp` in `tests/CMakeLists.txt` and build to confirm failure**

Run: `cmake --build build`
Expected: FAIL (`formats.hpp` and `std_regex.hpp` not found).

- [ ] **Step 3: Implement `include/oascpp/schema/std_regex.hpp` and `include/oascpp/schema/formats.hpp`**

- `include/oascpp/schema/std_regex.hpp`: inline `make_std_regex_matcher()` returning `PatternMatcher` using `std::regex_search` with `std::regex_constants::ECMAScript` (catching `std::regex_error` cleanly and returning `false`), plus `is_valid_std_regex(std::string_view)`.
- `include/oascpp/schema/formats.hpp`: pure C++17 zero-dependency validators for `date`, `time`, `date-time`, `duration`, `email`, `hostname`, `ipv4`, `ipv6`, `uuid`, `uri`, `uri-reference`, `json-pointer`, `relative-json-pointer`, and optional `regex` predicate parameter (`make_default_format_checker(std::function<bool(std::string_view)> regex_validator = {})`). Unknown formats return `true` per JSON Schema spec.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/schema/std_regex.hpp include/oascpp/schema/formats.hpp tests/test_formats_regex.cpp tests/CMakeLists.txt
git commit -m "feat(schema): add opt-in std_regex.hpp and formats.hpp headers"
```

---

### Task 10: Official JSON Schema 2020-12 Test Suite Integration (`oascpp_conformance_tests`)

**Files:**
- Modify: `CMakeLists.txt` (add `OASCPP_BUILD_CONFORMANCE_TESTS`, `OASCPP_CONFORMANCE_SUITE_DIR`)
- Modify: `tests/CMakeLists.txt` (add `FetchContent` for `JSON-Schema-Test-Suite` and `oascpp_conformance_tests` target)
- Create: `tests/conformance_runner.cpp`
- Modify: `README.md` (document new 2020-12 capabilities, `SchemaRegistry`, `OutputFormat`, `std_regex`/`formats`, and conformance test command)

- [ ] **Step 1: Add CMake options and `oascpp_conformance_tests` target**

In `CMakeLists.txt`:

```cmake
option(OASCPP_BUILD_CONFORMANCE_TESTS "Build the official JSON Schema 2020-12 conformance test runner" OFF)
set(OASCPP_CONFORMANCE_SUITE_DIR "" CACHE PATH "Optional local path to JSON-Schema-Test-Suite")
```

In `tests/CMakeLists.txt`: when `OASCPP_BUILD_CONFORMANCE_TESTS` is `ON`:
- `find_package(nlohmann_json REQUIRED)`
- If `OASCPP_CONFORMANCE_SUITE_DIR` is empty, fetch `https://github.com/json-schema-org/JSON-Schema-Test-Suite.git` (`GIT_TAG main`, `GIT_SHALLOW TRUE`) via `FetchContent`.
- Add `oascpp_conformance_tests` executable compiling `conformance_runner.cpp`, linking `oascpp::oascpp`, `GTest::gtest`, and `nlohmann_json::nlohmann_json`, defining `OASCPP_CONFORMANCE_SUITE_DIR`, and registering `add_test(NAME oascpp_conformance_tests COMMAND oascpp_conformance_tests)`.

- [ ] **Step 2: Implement `tests/conformance_runner.cpp`**

- Pre-load all `.json` files under `<suite>/remotes/` into a shared `oascpp::schema::SchemaRegistry` mapped to `http://localhost:1234/<relative_posix_path>`.
- Dynamically register GoogleTest tests via `::testing::RegisterTest(...)` for every file in `<suite>/tests/draft2020-12/*.json` (required) and `<suite>/tests/draft2020-12/optional/*.json` + `<suite>/tests/draft2020-12/optional/format/*.json` (optional).
- Configure `CompileOptions` with `dialect = Dialect::auto_detect`, `registry = &registry`; configure `ValidationOptions` with `pattern_matcher = make_std_regex_matcher()`, and for `optional/format/*.json` set `format_assertion = true` and `format_checker = make_default_format_checker(is_valid_std_regex)`.
- Enforce **zero skipped tests** on all required `draft2020-12/*.json` files. Maintain an explicit, documented `GTEST_SKIP` allowlist only for out-of-scope optional cases (e.g., arbitrary-precision `bignum`, IDN/IRI Unicode domain formats, ECMAScript regex features unsupported by `std::regex`).

- [ ] **Step 3: Configure with conformance tests enabled, run, and fix any edge-case failures revealed by the official suite**

Run:
```bash
cmake -S . -B build -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_CONFORMANCE_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```
Expected: `oascpp_tests` and `oascpp_conformance_tests` both pass with 100% pass rate on all required `draft2020-12/*.json` cases.

- [ ] **Step 4: Update `README.md` with new features and conformance test build instructions**

Update the Status, Schema engine notes, and Building sections of `README.md` to reflect full 2020-12 conformance, `SchemaRegistry`/`DocumentLoader`, `EvaluationResult`/`OutputFormat`, opt-in `std_regex.hpp`/`formats.hpp`, and `-DOASCPP_BUILD_CONFORMANCE_TESTS=ON`.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt tests/CMakeLists.txt tests/conformance_runner.cpp README.md
git commit -m "test(schema): integrate official JSON Schema 2020-12 conformance test suite"
```
