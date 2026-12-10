# Schema Subsystem Foundations for API Backends (Phase 0) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Upgrade `oascpp`'s JSON Schema subsystem with multi-entry compilation (`SchemaCompileSession`), arbitrary-entry validation (`validate(SchemaId, ...)`), per-resource dialects/vocabularies, subtree-scoped lazy resource discovery for non-schema documents, type introspection (`inspect.hpp`), annotation-only extension vocabularies (including OAS 3.1 base), and direction-aware `readOnly`/`writeOnly` enforcement, shipping as `oascpp` `0.4.0`.

**Architecture:** All changes live inside the schema subsystem (plus two `ErrorCode` enumerators in `error.hpp` and a sanitizer CMake option). `SchemaCompiler` becomes the internal engine driven by `SchemaCompileSession`, producing one immutable `CompiledSchema` with multiple entry `SchemaId`s and per-`SchemaResource` dialects/vocabularies. `ValidationRun` stays zero-allocation on the single-entry `flag` hot path and reuses its transactional annotation log for `AccessMode` enforcement.

**Tech Stack:** C++17 (zero third-party core dependencies; core free of `<regex>`, `<iostream>`, `<sstream>`), CMake 3.16+, GoogleTest v1.16.0, ASan/UBSan (`OASCPP_ENABLE_SANITIZERS`), official `JSON-Schema-Test-Suite` (`draft2020-12`).

**Design Spec:** `docs/superpowers/specs/2026-12-11-schema-foundations-for-api-backends-design.md`

---

## File Map

### Created Files
- `include/oascpp/schema/inspect.hpp` — `TypeHint`, `type_hint()`, `property_schemas()`, `item_schemas()`
- `src/schema/inspect.cpp` — static schema introspection implementation
- `tests/test_schema_session.cpp` — D1, D2, D5 tests (multi-entry, poisoning, 10k entries, arbitrary `SchemaId`, concurrency)
- `tests/test_schema_resources.cpp` — D3, D4 tests (non-schema root, subtree discovery, pending refs, per-resource dialects)
- `tests/test_schema_inspect.cpp` — D6 tests (all static rule table cases + cycles)
- `tests/test_schema_extensions.cpp` — D7, D8 tests (OAS 3.1 base vocab, custom extension vocab, `AccessMode` request/response + rollback)

### Modified Files
- `CMakeLists.txt` — add `src/schema/inspect.cpp`, `OASCPP_ENABLE_SANITIZERS`, bump project version to `0.4.0`
- `tests/CMakeLists.txt` — add the 4 new test files to `oascpp_tests`
- `include/oascpp/version.hpp` — bump version macros to `0.4.0`
- `include/oascpp/error.hpp` — add `object_read_only_property`, `object_write_only_property` + `to_string`
- `include/oascpp/schema/compiled_schema.hpp` — `entries_`, `contains()`, per-resource `dialect`/`vocabularies`/`resource_profiles_`, `keyword_value()`, `has_access_keywords_`
- `include/oascpp/schema/compiler.hpp` — `CompileOptions` (`max_schemas`, `max_documents`, `default_dialect`, `ExtensionVocabulary`), `SchemaCompileSession`, pending references
- `include/oascpp/schema/validator.hpp` — `AccessMode`, `validate(SchemaId, ...)`, `evaluate(SchemaId, ...)`
- `include/oascpp/schema/schema.hpp` — include `<oascpp/schema/inspect.hpp>`
- `src/schema/compiler.cpp`, `src/schema/detail/compiler_resources.cpp`, `src/schema/detail/compiler_references.cpp`, `src/schema/detail/compiler_keyword_core.cpp`, `src/schema/detail/compiler_keyword_string_array.cpp`, `src/schema/detail/compiler_keyword_object_composition.cpp`
- `src/schema/detail/validation_run.hpp`, `src/schema/validator.cpp`, `src/schema/detail/validator_helpers.cpp`, `src/schema/detail/validator_number_string_array.cpp`, `src/schema/detail/validator_object.cpp`
- `README.md` — document new Phase 0 APIs

---

### Task 1: Compile Limits (D5) & Sanitizer Build Option

**Files:**
- Modify: `CMakeLists.txt:39-51`
- Modify: `include/oascpp/schema/compiler.hpp:31-42`
- Modify: `src/schema/compiler.cpp:146-153`
- Modify: `src/schema/detail/compiler_resources.cpp:280-290`
- Test: `tests/test_schema.cpp` (verify existing tests pass without modification)

- [ ] **Step 1: Add `OASCPP_ENABLE_SANITIZERS` to `CMakeLists.txt`**

In `CMakeLists.txt`, right after the `OASCPP_ENABLE_WARNINGS` block (around line 46), add:

```cmake
option(OASCPP_ENABLE_SANITIZERS "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(OASCPP_ENABLE_SANITIZERS)
  if(MSVC)
    target_compile_options(oascpp PUBLIC /fsanitize=address)
  else()
    target_compile_options(oascpp PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(oascpp PUBLIC -fsanitize=address,undefined)
  endif()
endif()
```

- [ ] **Step 2: Update `CompileOptions` defaults and limit messages**

In `include/oascpp/schema/compiler.hpp` lines 31-35, change:

```cpp
struct CompileOptions {
  Dialect dialect = Dialect::draft2020_12;
  std::size_t max_schemas = std::size_t{1} << 20;
  std::size_t max_documents = 1024;
  std::size_t max_depth = 256;
```

In `src/schema/compiler.cpp` lines 146-153, update the limit messages to name the limit and its configured value:

```cpp
  if (depth_ >= options_.max_depth) {
    fail(ErrorCode::schema_invalid, "max_depth (" + std::to_string(options_.max_depth) + ") exceeded");
    return no_schema;
  }
  if (schema_.nodes_.size() >= options_.max_schemas) {
    fail(ErrorCode::schema_invalid, "max_schemas (" + std::to_string(options_.max_schemas) + ") exceeded");
    return no_schema;
  }
```

In `src/schema/detail/compiler_resources.cpp` right before `schema_.documents_.push_back(document.get());` (line 284), add:

```cpp
  if (schema_.documents_.size() >= options_.max_documents) {
    fail(ErrorCode::schema_invalid, "max_documents (" + std::to_string(options_.max_documents) + ") exceeded");
    return no_resource;
  }
```

- [ ] **Step 3: Build and run existing tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`, zero compiler warnings.

- [ ] **Step 4: Commit**

```bash
git add CMakeLists.txt include/oascpp/schema/compiler.hpp src/schema/compiler.cpp src/schema/detail/compiler_resources.cpp
git commit -m "feat(schema): raise compile limits, add max_documents and OASCPP_ENABLE_SANITIZERS"
```

---

### Task 2: Arbitrary Entry Validation (`validate(SchemaId, ...)`, D2)

**Files:**
- Modify: `include/oascpp/schema/compiled_schema.hpp:228-266,320-345`
- Modify: `include/oascpp/schema/validator.hpp:29-48`
- Modify: `src/schema/detail/validation_run.hpp:21-26`
- Modify: `src/schema/validator.cpp:26-54,251-274`
- Create: `tests/test_schema_session.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_schema_session.cpp`)

- [ ] **Step 1: Write failing tests in `tests/test_schema_session.cpp`**

Create `tests/test_schema_session.cpp`:

```cpp
#include <gtest/gtest.h>

#include <oascpp/schema/schema.hpp>
#include <thread>
#include <vector>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaSession, validates_from_explicit_schema_id_and_rejects_foreign_id) {
  const auto doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
          {"name", Json::object({{"type", "string"}, {"minLength", 2}})},
          {"age", Json::object({{"type", "integer"}, {"minimum", 0}})},
      })},
  }));
  const auto compiled = js::compile_schema(doc, doc.root());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& graph = compiled.value();

  EXPECT_TRUE(graph.contains(graph.root()));
  EXPECT_FALSE(graph.contains(js::no_schema));
  EXPECT_FALSE(graph.contains(static_cast<js::SchemaId>(graph.size())));

  // Pick the compiled `name` property subschema directly by SchemaId.
  const js::SchemaNode& root_node = graph.node(graph.root());
  js::SchemaId name_id = js::no_schema;
  for (std::uint32_t i = 0; i < root_node.properties.count; ++i) {
    const js::MemberEntry& member = graph.member_at(root_node.properties, i);
    if (graph.key(member) == "name") {
      name_id = member.schema;
    }
  }
  ASSERT_NE(name_id, js::no_schema);

  const js::Validator validator(graph);
  EXPECT_TRUE(validator.validate(name_id, make_document(Json("alice")).root()).ok());
  EXPECT_FALSE(validator.validate(name_id, make_document(Json("a")).root()).ok());

  const auto bad_entry = validator.validate(static_cast<js::SchemaId>(graph.size() + 5), make_document(Json("x")).root());
  EXPECT_FALSE(bad_entry.ok());
  EXPECT_EQ(bad_entry.first_error_code(), ErrorCode::schema_invalid);
  EXPECT_EQ(bad_entry.first_error()->message, "entry schema is not part of this compiled graph");

  const auto eval_bad = validator.evaluate(js::no_schema, make_document(Json("x")).root());
  EXPECT_FALSE(eval_bad.ok());
  EXPECT_EQ(eval_bad.first_error_code(), ErrorCode::schema_invalid);
}

TEST(OascppSchemaSession, validates_different_entries_concurrently_on_one_validator) {
  const auto doc = make_document(Json::object({
      {"properties", Json::object({
          {"s", Json::object({{"type", "string"}})},
          {"n", Json::object({{"type", "integer"}})},
      })},
  }));
  const auto compiled = js::compile_schema(doc, doc.root());
  ASSERT_TRUE(compiled.has_value());
  const js::CompiledSchema& graph = compiled.value();
  const js::SchemaNode& root_node = graph.node(graph.root());
  js::SchemaId s_id = js::no_schema;
  js::SchemaId n_id = js::no_schema;
  for (std::uint32_t i = 0; i < root_node.properties.count; ++i) {
    const js::MemberEntry& m = graph.member_at(root_node.properties, i);
    if (graph.key(m) == "s") s_id = m.schema;
    if (graph.key(m) == "n") n_id = m.schema;
  }
  ASSERT_NE(s_id, js::no_schema);
  ASSERT_NE(n_id, js::no_schema);

  const js::Validator validator(graph);
  const auto str_doc = make_document(Json("ok"));
  const auto int_doc = make_document(Json(42));

  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&, t]() {
      for (int i = 0; i < 200; ++i) {
        if ((t + i) % 2 == 0) {
          EXPECT_TRUE(validator.validate(s_id, str_doc.root()).ok());
          EXPECT_FALSE(validator.validate(s_id, int_doc.root()).ok());
        } else {
          EXPECT_TRUE(validator.validate(n_id, int_doc.root()).ok());
          EXPECT_FALSE(validator.validate(n_id, str_doc.root()).ok());
        }
      }
    });
  }
  for (std::thread& th : threads) {
    th.join();
  }
}

}  // namespace
```

Add `test_schema_session.cpp` to `add_executable(oascpp_tests ...)` in `tests/CMakeLists.txt`.

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`contains` and `validate(SchemaId, ...)` do not exist yet).

- [ ] **Step 3: Implement `CompiledSchema::contains` / `entries_` and `Validator::validate(SchemaId, ...)` / `evaluate(SchemaId, ...)`**

In `include/oascpp/schema/compiled_schema.hpp`, add public methods to `CompiledSchema`:

```cpp
  [[nodiscard]] bool valid() const noexcept { return !entries_.empty() || root_ != no_schema; }
  [[nodiscard]] bool contains(SchemaId id) const noexcept { return id != no_schema && id < nodes_.size(); }
  [[nodiscard]] std::size_t entry_count() const noexcept { return entries_.size(); }
  [[nodiscard]] SchemaId entry(std::size_t index) const { return entries_.at(index); }
```

And add private member `std::vector<SchemaId> entries_;` to `CompiledSchema` (and in `SchemaCompiler::compile_root`, push `root_id` into `schema_.entries_`).

In `include/oascpp/schema/validator.hpp`, add to `Validator` and free functions:

```cpp
class Validator {
 public:
  explicit Validator(const CompiledSchema& schema, ValidationOptions options = ValidationOptions());

  [[nodiscard]] ValidationResult validate(ValueView instance) const;
  [[nodiscard]] ValidationResult validate(SchemaId entry, ValueView instance) const;

  [[nodiscard]] EvaluationResult evaluate(ValueView instance) const;
  [[nodiscard]] EvaluationResult evaluate(SchemaId entry, ValueView instance) const;

 private:
  const CompiledSchema& schema_;
  ValidationOptions options_;
};

[[nodiscard]] ValidationResult validate(const CompiledSchema& schema, ValueView instance,
                                        ValidationOptions options = ValidationOptions());
[[nodiscard]] ValidationResult validate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        ValidationOptions options = ValidationOptions());

[[nodiscard]] EvaluationResult evaluate(const CompiledSchema& schema, ValueView instance,
                                        ValidationOptions options = ValidationOptions());
[[nodiscard]] EvaluationResult evaluate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        ValidationOptions options = ValidationOptions());
```

In `src/schema/detail/validation_run.hpp`, update `execute` and `execute_evaluate`:

```cpp
  ValidationResult execute(SchemaId entry, ValueView instance);
  EvaluationResult execute_evaluate(SchemaId entry, ValueView instance);
```

In `src/schema/validator.cpp`, update `execute`, `execute_evaluate`, and `Validator` methods:

```cpp
ValidationResult ValidationRun::execute(SchemaId entry, ValueView instance) {
  if (!schema_.valid()) {
    ValidationError error;
    error.code = ErrorCode::schema_invalid;
    error.message = "compiled schema is invalid";
    result_.add_error(std::move(error));
    return std::move(result_);
  }
  if (!schema_.contains(entry)) {
    ValidationError error;
    error.code = ErrorCode::schema_invalid;
    error.message = "entry schema is not part of this compiled graph";
    result_.add_error(std::move(error));
    return std::move(result_);
  }
  if (!instance.valid()) {
    ValidationError error;
    error.code = ErrorCode::invalid_value;
    error.message = "instance is empty";
    result_.add_error(std::move(error));
    return std::move(result_);
  }
  ErrorPath path;
  check(entry, instance, &path);
  return std::move(result_);
}

EvaluationResult ValidationRun::execute_evaluate(SchemaId entry, ValueView instance) {
  EvaluationResult evaluation;
  evaluation.validation = execute(entry, instance);
  evaluation.annotations = std::move(annotations_);
  if (options_.output_format == OutputFormat::detailed) {
    evaluation.output = build_output_tree(evaluation.validation, evaluation.annotations);
  }
  return evaluation;
}
```

And forward `validate(instance)` -> `validate(schema_.root(), instance)`, `evaluate(instance)` -> `evaluate(schema_.root(), instance)`, plus the new free functions.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add tests/CMakeLists.txt tests/test_schema_session.cpp include/oascpp/schema/compiled_schema.hpp include/oascpp/schema/validator.hpp src/schema/compiler.cpp src/schema/detail/validation_run.hpp src/schema/validator.cpp
git commit -m "feat(schema): support validating and evaluating from any SchemaId"
```

---

### Task 3: Multi-Entry Compile Session (`SchemaCompileSession`, D1)

**Files:**
- Modify: `include/oascpp/schema/compiled_schema.hpp` (friend `SchemaCompileSession`)
- Modify: `include/oascpp/schema/compiler.hpp` (declare `SchemaCompileSession`, give `SchemaCompiler` session methods)
- Modify: `src/schema/compiler.cpp` (implement `SchemaCompileSession`, reimplement `SchemaCompiler::compile` via session)
- Test: `tests/test_schema_session.cpp`

- [ ] **Step 1: Write failing tests for `SchemaCompileSession` in `tests/test_schema_session.cpp`**

Append to `tests/test_schema_session.cpp`:

```cpp
TEST(OascppSchemaSession, shares_ref_memo_across_multiple_entries_in_one_session) {
  const auto doc = make_document(Json::object({
      {"components", Json::object({
          {"schemas", Json::object({
              {"Id", Json::object({{"type", "integer"}, {"minimum", 1}})},
              {"Pet", Json::object({
                  {"type", "object"},
                  {"properties", Json::object({{"id", Json::object({{"$ref", "#/components/schemas/Id"}})}})},
                  {"required", Json::array({"id"})},
              })},
              {"Owner", Json::object({
                  {"type", "object"},
                  {"properties", Json::object({{"petId", Json::object({{"$ref", "#/components/schemas/Id"}})}})},
                  {"required", Json::array({"petId"})},
              })},
          })},
      })},
  }));

  js::SchemaCompileSession session(doc);
  const auto id_entry = session.add_entry_by_reference("#/components/schemas/Id", "");
  const auto pet_entry = session.add_entry_by_reference("#/components/schemas/Pet", "");
  const auto owner_entry = session.add_entry_by_reference("#/components/schemas/Owner", "");
  ASSERT_TRUE(id_entry.has_value()) << id_entry.error().message;
  ASSERT_TRUE(pet_entry.has_value()) << pet_entry.error().message;
  ASSERT_TRUE(owner_entry.has_value()) << owner_entry.error().message;

  // Adding the same location twice returns the exact same SchemaId.
  const auto id_again = session.add_entry_by_reference("#/components/schemas/Id", "");
  ASSERT_TRUE(id_again.has_value());
  EXPECT_EQ(id_again.value(), id_entry.value());

  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& graph = compiled.value();
  EXPECT_EQ(graph.entry_count(), 3u);
  EXPECT_EQ(graph.root(), id_entry.value());

  // Both Pet.id and Owner.petId point to the exact same compiled Id node.
  const js::Validator validator(graph);
  EXPECT_TRUE(validator.validate(pet_entry.value(), make_document(Json::object({{"id", 5}})).root()).ok());
  EXPECT_FALSE(validator.validate(pet_entry.value(), make_document(Json::object({{"id", 0}})).root()).ok());
  EXPECT_TRUE(validator.validate(owner_entry.value(), make_document(Json::object({{"petId", 7}})).root()).ok());
  EXPECT_FALSE(validator.validate(owner_entry.value(), make_document(Json::object({{"petId", "bad"}})).root()).ok());
}

TEST(OascppSchemaSession, poisons_session_on_first_error) {
  const auto doc = make_document(Json::object({
      {"good", Json::object({{"type", "string"}})},
      {"bad", Json::object({{"type", 123}})},
  }));
  js::SchemaCompileSession session(doc);
  const auto bad = session.add_entry(js::DocumentRef{0, doc.root().find("bad").index()});
  EXPECT_FALSE(bad.has_value());
  EXPECT_EQ(bad.error().code, ErrorCode::schema_invalid);

  const auto after = session.add_entry(js::DocumentRef{0, doc.root().find("good").index()});
  EXPECT_FALSE(after.has_value());
  EXPECT_EQ(after.error().code, ErrorCode::schema_invalid);

  const auto finished = std::move(session).finish();
  EXPECT_FALSE(finished.has_value());
  EXPECT_EQ(finished.error().code, ErrorCode::schema_invalid);
}

TEST(OascppSchemaSession, add_document_allows_cross_document_entries) {
  const auto root_doc = make_document(Json::object({
      {"entry", Json::object({{"$ref", "https://example.com/types.json#/$defs/Positive"}})},
  }));
  auto types_doc = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$defs", Json::object({{"Positive", Json::object({{"type", "integer"}, {"minimum", 1}})}})},
  })));

  js::SchemaCompileSession session(root_doc);
  const auto doc_idx = session.add_document("https://example.com/types.json", types_doc);
  ASSERT_TRUE(doc_idx.has_value()) << doc_idx.error().message;
  EXPECT_EQ(doc_idx.value(), 1u);

  const auto entry = session.add_entry(js::DocumentRef{0, root_doc.root().find("entry").index()});
  ASSERT_TRUE(entry.has_value()) << entry.error().message;

  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  EXPECT_TRUE(js::validate(compiled.value(), entry.value(), make_document(Json(3)).root()).ok());
  EXPECT_FALSE(js::validate(compiled.value(), entry.value(), make_document(Json(0)).root()).ok());
}

TEST(OascppSchemaSession, compiles_ten_thousand_distinct_entries) {
  oascpp::DocumentBuilder builder;
  const auto root_id = builder.make_object();
  std::vector<std::uint32_t> node_indices;
  node_indices.reserve(10000);
  for (int i = 0; i < 10000; ++i) {
    const auto schema_obj = builder.make_object();
    static_cast<void>(builder.append_member(schema_obj, "type", builder.make_string("integer")));
    static_cast<void>(builder.append_member(schema_obj, "minimum", builder.make_integer(i)));
    static_cast<void>(builder.append_member(root_id, "s" + std::to_string(i), schema_obj));
    node_indices.push_back(schema_obj);
  }
  const oascpp::ParsedDocument doc = builder.finish();

  js::SchemaCompileSession session(doc);
  js::SchemaId last_id = js::no_schema;
  for (std::uint32_t idx : node_indices) {
    const auto r = session.add_entry(js::DocumentRef{0, idx});
    ASSERT_TRUE(r.has_value()) << r.error().message;
    last_id = r.value();
  }
  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  EXPECT_EQ(compiled.value().entry_count(), 10000u);
  EXPECT_TRUE(js::validate(compiled.value(), last_id, make_document(Json(9999)).root()).ok());
  EXPECT_FALSE(js::validate(compiled.value(), last_id, make_document(Json(9998)).root()).ok());
}
```

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`SchemaCompileSession` not defined).

- [ ] **Step 3: Implement `SchemaCompileSession` in `compiler.hpp` and `compiler.cpp`**

In `include/oascpp/schema/compiler.hpp`, add `class SchemaCompileSession` holding `std::unique_ptr<SchemaCompiler> compiler_;` (or `SchemaCompiler` by value — since `SchemaCompiler` is declared in the same header, holding `SchemaCompiler` by value avoids heap allocation; just declare `SchemaCompileSession` right after `SchemaCompiler` and make it a friend of `SchemaCompiler` and `CompiledSchema`):

```cpp
class SchemaCompileSession {
 public:
  explicit SchemaCompileSession(const ParsedDocument& root_document, CompileOptions options = CompileOptions());
  ~SchemaCompileSession() = default;
  SchemaCompileSession(SchemaCompileSession&&) noexcept = default;
  SchemaCompileSession& operator=(SchemaCompileSession&&) noexcept = default;
  SchemaCompileSession(const SchemaCompileSession&) = delete;
  SchemaCompileSession& operator=(const SchemaCompileSession&) = delete;

  [[nodiscard]] Result<std::uint32_t> add_document(std::string_view uri,
                                                   std::shared_ptr<const ParsedDocument> document);

  [[nodiscard]] Result<SchemaId> add_entry(DocumentRef location, std::string_view base_uri = {});

  [[nodiscard]] Result<SchemaId> add_entry_by_reference(std::string_view reference, std::string_view base_uri);

  [[nodiscard]] Result<CompiledSchema> finish() &&;

 private:
  SchemaCompiler compiler_;
  bool finished_ = false;
};
```

In `src/schema/compiler.cpp`:
- `SchemaCompileSession` constructor initializes `compiler_(root_document, options)` and builds `source_locations_` for document 0 (`build_source_locations(0, root_document.root())`).
- `add_document(uri, document)`:
  - If `compiler_.failed_`, return `Error{compiler_.error_code_, compiler_.error_message_}`.
  - Validate `document != nullptr` (else fail `ErrorCode::invalid_value`) and `schema_.documents_.size() < options_.max_documents` (else fail `ErrorCode::schema_invalid`).
  - Append `document.get()` to `schema_.documents_`, move `document` into `schema_.owned_external_documents_`, record canonical URI in `document_uris_`, build source locations for `doc_index`, and return `doc_index`.
- `add_entry(location, base_uri)`:
  - If `finished_` or `compiler_.failed_`, return error.
  - Validate `location.doc_index < schema_.documents_.size()` and `view.valid()`.
  - Ensure resources exist for `location` (in Task 5 this becomes subtree-scoped lazy discovery; in this task, initialize root resource if document has none yet, keeping Task 3 green before Task 5 refines discovery).
  - Compile via `compile_schema_in(location.doc_index, view)`. If `compiler_.failed_`, return error.
  - Record `id` in `schema_.entries_` (avoiding duplicate entry in `entries_` if already registered, or recording once per distinct `add_entry`? Spec: "Repeated calls for the same location return the same SchemaId." Record in `entries_` only if not already present so `entry_count()` reflects unique entries).
  - If `schema_.root_ == no_schema`, set `schema_.root_ = id`.
  - Return `id`.
- `add_entry_by_reference(reference, base_uri)`:
  - Resolve `reference` against `base_uri` using `resolve_reference_from_base(reference, base_uri)` (a helper wrapping `resolve_reference`), then register in `entries_` and return `SchemaId`.
- `finish() &&`:
  - Mark `finished_ = true`. If `compiler_.failed_`, return error.
  - Call `compiler_.finalize_resources()`. If `compiler_.failed_`, return error.
  - Push sentinel `'\0'` onto `schema_.text_`.
  - Return `std::move(compiler_.schema_)`.
- Reimplement `SchemaCompiler::compile(document, root, options)` using `SchemaCompileSession`:
  - For `SchemaCompiler::compile`, run `resolve_dialect(root)` + `discover_resources(0, root, options.base_uri)` + `add_entry(DocumentRef{0, root.index()})` + `finish()`.

- [ ] **Step 4: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1` (including all new `OascppSchemaSession.*` tests).

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/schema/compiled_schema.hpp include/oascpp/schema/compiler.hpp src/schema/compiler.cpp src/schema/detail/compiler_references.cpp tests/test_schema_session.cpp
git commit -m "feat(schema): add SchemaCompileSession for multi-entry compilation"
```

---

### Task 4: Per-Resource Dialect & Vocabularies (D3)

**Files:**
- Modify: `include/oascpp/schema/compiled_schema.hpp` (add `dialect`, `vocabularies` to `SchemaResource`; add `resource_profiles_` and accessors to `CompiledSchema`)
- Modify: `include/oascpp/schema/compiler.hpp` (add `CompileOptions::default_dialect`, pass `ResourceId` or active resource profile/vocab helpers)
- Modify: `src/schema/compiler.cpp`
- Modify: `src/schema/detail/compiler_resources.cpp`
- Modify: `src/schema/detail/compiler_keyword_core.cpp`
- Modify: `src/schema/detail/compiler_keyword_string_array.cpp`
- Modify: `src/schema/detail/compiler_keyword_object_composition.cpp`
- Modify: `src/schema/validator.cpp`
- Modify: `src/schema/detail/validator_number_string_array.cpp`
- Create: `tests/test_schema_resources.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_schema_resources.cpp`)

- [ ] **Step 1: Write failing tests in `tests/test_schema_resources.cpp`**

Create `tests/test_schema_resources.cpp`:

```cpp
#include <gtest/gtest.h>

#include <memory>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaResources, mixes_per_resource_dialects_and_vocabularies_in_one_graph) {
  js::SchemaRegistry registry;
  // Custom meta-schema that turns on format-assertion.
  auto assert_meta = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/meta-format-assert"},
      {"$vocabulary", Json::object({
          {"https://json-schema.org/draft/2020-12/vocab/core", true},
          {"https://json-schema.org/draft/2020-12/vocab/applicator", true},
          {"https://json-schema.org/draft/2020-12/vocab/validation", true},
          {"https://json-schema.org/draft/2020-12/vocab/format-assertion", true},
      })},
  })));
  ASSERT_TRUE(registry.add("https://example.com/meta-format-assert", assert_meta).has_value());

  // External resource that uses the format-assertion meta-schema.
  auto strict_email = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/strict-email.json"},
      {"$schema", "https://example.com/meta-format-assert"},
      {"type", "string"},
      {"format", "email"},
  })));
  ASSERT_TRUE(registry.add("https://example.com/strict-email.json", strict_email).has_value());

  // Root uses standard 2020-12 (format is annotation-only), but references strict_email.
  const auto root = make_document(Json::object({
      {"$schema", "https://json-schema.org/draft/2020-12/schema"},
      {"type", "object"},
      {"properties", Json::object({
          {"loose", Json::object({{"type", "string"}, {"format", "email"}})},
          {"strict", Json::object({{"$ref", "https://example.com/strict-email.json"}})},
      })},
  }));

  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  opts.registry = &registry;
  const auto compiled = js::Schema::compile(root, opts);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  js::ValidationOptions vopts;
  vopts.format_checker = [](std::string_view fmt, std::string_view val) {
    return fmt == "email" && val.find('@') != std::string_view::npos;
  };
  // `loose` is in 2020-12 (annotation-only), so "not-email" passes; `strict` asserts format.
  EXPECT_TRUE(compiled.value().validate(
      make_document(Json::object({{"loose", "not-email"}, {"strict", "a@b.com"}})).root(), vopts).ok());
  EXPECT_FALSE(compiled.value().validate(
      make_document(Json::object({{"loose", "not-email"}, {"strict", "not-email"}})).root(), vopts).ok());
}

TEST(OascppSchemaResources, default_dialect_applies_to_resources_without_dollar_schema) {
  const auto doc = make_document(Json::object({
      {"components", Json::object({
          {"schemas", Json::object({
              {"Item", Json::object({{"type", "string"}})},
          })},
      })},
  }));
  js::CompileOptions opts;
  opts.default_dialect = js::Dialect::openapi31;
  js::SchemaCompileSession session(doc, opts);
  const auto entry = session.add_entry_by_reference("#/components/schemas/Item", "");
  ASSERT_TRUE(entry.has_value()) << entry.error().message;
  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::SchemaNode& node = compiled.value().node(entry.value());
  EXPECT_EQ(compiled.value().resource(node.resource_id).dialect, js::Dialect::openapi31);
}

TEST(OascppSchemaResources, unsupported_dialect_in_subresource_reports_uri) {
  const auto doc = make_document(Json::object({
      {"$id", "https://example.com/root.json"},
      {"$defs", Json::object({
          {"legacy", Json::object({
              {"$id", "https://example.com/legacy.json"},
              {"$schema", "http://json-schema.org/draft-07/schema#"},
              {"type", "string"},
          })},
      })},
      {"$ref", "https://example.com/legacy.json"},
  }));
  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  const auto compiled = js::Schema::compile(doc, opts);
  EXPECT_FALSE(compiled.has_value());
  EXPECT_EQ(compiled.error().code, ErrorCode::unsupported_dialect);
  EXPECT_NE(compiled.error().message.find("https://example.com/legacy.json"), std::string::npos);
}

}  // namespace
```

Add `test_schema_resources.cpp` to `tests/CMakeLists.txt`.

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`default_dialect` and `SchemaResource::dialect` do not exist).

- [ ] **Step 3: Move dialect & vocabularies to `SchemaResource` and update compiler & validator**

1. In `include/oascpp/schema/compiled_schema.hpp`:
   - Add `Dialect dialect = Dialect::draft2020_12;` and `std::uint16_t vocabularies = vocab_standard;` to `SchemaResource`.
   - Add `std::vector<DialectProfile> resource_profiles_;` to `CompiledSchema`.
   - Add `[[nodiscard]] const DialectProfile& resource_profile(ResourceId id) const noexcept` (bounds-checked fallback to `profile_`) and `[[nodiscard]] std::uint16_t resource_vocabularies(ResourceId id) const noexcept`.
   - Mark `CompiledSchema::profile()` and `CompiledSchema::vocabularies()` as deprecated in comments; keep them synced with the root entry's resource at `finish()`.
2. In `include/oascpp/schema/compiler.hpp`:
   - Add `Dialect default_dialect = Dialect::auto_detect;` to `CompileOptions`.
   - Track `ResourceId active_resource_ = 0;` on `SchemaCompiler` (saved/restored in `compile_schema` around `fill_node`).
   - Add helpers:
     - `const DialectProfile& active_profile() const noexcept` -> `schema_.resource_profile(active_resource_)`
     - `bool vocabulary_active(std::uint16_t bit) const noexcept` -> `(schema_.resource_vocabularies(active_resource_) & bit) != 0`
   - Replace `resolve_dialect(ValueView)` with `resolve_resource_dialect(ResourceId id, ValueView resource_root, ResourceId enclosing_resource, std::string_view uri)`:
     - Follow Spec D3 rules 1–4:
       1. If `resource_root` is an object with string `$schema`, resolve known URIs or custom meta-schema via `load_meta_schema_vocabularies(uri, out_vocabularies)`. (Note: if `options_.dialect != Dialect::auto_detect` AND `options_.default_dialect == Dialect::auto_detect` AND this is the root resource without `$schema`, keep `options_.dialect` for backward compatibility. When `$schema` is explicitly present on a sub-resource or when `auto_detect` is active, honor it!)
       2. Else if `enclosing_resource != no_resource`, inherit `dialect` and `vocabularies` from `enclosing_resource`.
       3. Else if `options_.default_dialect != Dialect::auto_detect`, use `options_.default_dialect`.
       4. Else use `options_.dialect == Dialect::auto_detect ? Dialect::draft2020_12 : options_.dialect`.
     - If `!profile.supported`, call `fail(ErrorCode::unsupported_dialect, "unsupported dialect for resource " + std::string(uri))`.
     - Store `dialect`, `vocabularies` on `schema_.resources_[id]` and `profile` in `schema_.resource_profiles_[id]`.
3. Update every keyword reader (`compiler_keyword_core.cpp`, `compiler_keyword_string_array.cpp`, `compiler_keyword_object_composition.cpp`) to use `active_profile()` instead of `schema_.profile_`.
4. Update `src/schema/validator.cpp` lines 198 & 204 to use `schema_.resource_profile(node.resource_id).ref_siblings_apply`, and `src/schema/detail/validator_number_string_array.cpp` line 71 to use `(schema_.resource_vocabularies(node.resource_id) & vocab_format_assertion) != 0`.

- [ ] **Step 4: Build and run all tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add tests/CMakeLists.txt tests/test_schema_resources.cpp include/oascpp/schema/compiled_schema.hpp include/oascpp/schema/compiler.hpp src/schema/compiler.cpp src/schema/detail/compiler_resources.cpp src/schema/detail/compiler_keyword_core.cpp src/schema/detail/compiler_keyword_string_array.cpp src/schema/detail/compiler_keyword_object_composition.cpp src/schema/validator.cpp src/schema/detail/validator_number_string_array.cpp
git commit -m "feat(schema): make dialect and vocabularies per-resource"
```

---

### Task 5: Subtree-Scoped Lazy Resource Discovery & Order-Independent Pending Refs (D4)

**Files:**
- Modify: `include/oascpp/schema/compiler.hpp` (document URI tracking, `PendingRef` struct, `resolve_pending_references()`)
- Modify: `src/schema/compiler.cpp`
- Modify: `src/schema/detail/compiler_resources.cpp`
- Modify: `src/schema/detail/compiler_references.cpp`
- Test: `tests/test_schema_resources.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_schema_resources.cpp`**

Append to `tests/test_schema_resources.cpp`:

```cpp
TEST(OascppSchemaResources, discovers_id_and_anchor_inside_non_schema_document_regardless_of_entry_order) {
  // OpenAPI-shaped root: root is NOT a schema; components/schemas/* are.
  const auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Pets"}, {"version", "1.0"}})},
      {"components", Json::object({
          {"schemas", Json::object({
              {"Pet", Json::object({
                  {"type", "object"},
                  {"properties", Json::object({
                      {"tag", Json::object({{"$ref", "https://example.com/tag.json#tagAnchor"}})},
                  })},
                  {"required", Json::array({"tag"})},
              })},
              {"Tag", Json::object({
                  {"$id", "https://example.com/tag.json"},
                  {"$defs", Json::object({
                      {"inner", Json::object({
                          {"$anchor", "tagAnchor"},
                          {"type", "string"},
                          {"minLength", 3},
                      })},
                  })},
              })},
          })},
      })},
  }));

  // Deliberately register Pet BEFORE Tag so Pet's $ref must be resolved at finish().
  js::SchemaCompileSession session(doc);
  const auto pet_id = session.add_entry_by_reference("#/components/schemas/Pet", "");
  ASSERT_TRUE(pet_id.has_value()) << pet_id.error().message;
  const auto tag_id = session.add_entry_by_reference("#/components/schemas/Tag", "");
  ASSERT_TRUE(tag_id.has_value()) << tag_id.error().message;

  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  const js::Validator validator(compiled.value());
  EXPECT_TRUE(validator.validate(pet_id.value(), make_document(Json::object({{"tag", "dog"}})).root()).ok());
  EXPECT_FALSE(validator.validate(pet_id.value(), make_document(Json::object({{"tag", "no"}})).root()).ok());
}

TEST(OascppSchemaResources, unresolved_anchor_error_explains_compiled_subtree_scope) {
  const auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"components", Json::object({
          {"schemas", Json::object({
              {"A", Json::object({{"$ref", "#missingAnchor"}})},
          })},
      })},
  }));
  js::SchemaCompileSession session(doc);
  const auto a = session.add_entry_by_reference("#/components/schemas/A", "");
  // Either fails during add_entry or at finish(); finish() must report unresolved_reference.
  const auto finished = std::move(session).finish();
  EXPECT_FALSE(finished.has_value());
  EXPECT_EQ(finished.error().code, ErrorCode::unresolved_reference);
  EXPECT_NE(finished.error().message.find("compiled schema subtrees"), std::string::npos);
}
```

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="OascppSchemaResources.*"`
Expected: FAIL (cannot resolve `https://example.com/tag.json#tagAnchor` when `Pet` is added before `Tag`).

- [ ] **Step 3: Implement subtree-scoped lazy `discover_resources` and `PendingRef` resolution**

Key design details in `compiler.hpp`, `compiler_resources.cpp`, `compiler_references.cpp`, and `compiler.cpp`:

1. **Separate document URI table from schema resource table:**
   - Store `std::vector<std::string> document_uris_;` and `std::unordered_map<std::string, std::uint32_t> document_by_uri_;` on `SchemaCompiler`.
   - Document 0's URI is `detail::canonical_uri(options_.base_uri)`.
   - `add_document(uri, doc)` and `load_document(canonical_uri)` register the document in `document_by_uri_` WITHOUT assuming the document root is a schema resource!
2. **Subtree-scoped `discover_resources(std::uint32_t doc_index, ValueView subtree_root, std::string_view base_uri, ResourceId enclosing_resource)`:**
   - Ensure `resource_of_node_[doc_index]` is sized to `document_at(doc_index).node_count()` filled with `no_resource` (only on first visit to that document — do NOT `.assign(...)` and wipe previous subtrees!).
   - If `resource_of_node_[doc_index][subtree_root.index()] != no_resource`, return immediately (already discovered).
   - Create a `SchemaResource` for `subtree_root` (using its `$id` resolved against `base_uri` if present, else `base_uri`), resolve its dialect via `resolve_resource_dialect(...)`, and iteratively walk ONLY schema-valued keywords beneath `subtree_root`, creating child `SchemaResource`s on nested `$id`s and recording `$anchor`/`$dynamicAnchor`.
   - In `compile_schema(ValueView view)`: before filling the node, if `resource_of_node_[active_doc_][source] == no_resource`, invoke `discover_resources(active_doc_, view, enclosing_base, enclosing_resource)`!
3. **JSON Pointer fragments vs. `$id` / plain-name fragments in `resolve_reference`:**
   - If `fragment` starts with `/` (JSON Pointer) and `target_base` matches a known `SchemaResource`, descend from that resource's root; else if `target_base` matches a known document (or empty -> `active_doc_`), descend from that document's root! This lets `#/components/schemas/Id` work in non-schema OpenAPI documents where document 0's root is NOT a schema resource.
4. **Deferred resolution (`PendingRef`) for order-independent `add_entry`:**
   - Add to `SchemaCompiler`:
     ```cpp
     struct PendingRef {
       SchemaId owner_node = no_schema;
       ResourceId from_resource = 0;
       std::string ref;
       bool is_dynamic = false;
     };
     std::vector<PendingRef> pending_refs_;
     ```
   - When `resolve_reference` / `resolve_dynamic_reference` runs **inside a session before `finish()`** (`defer_unresolved_refs_ == true`) and cannot yet find `target_base` (no external document loaded) or cannot find a plain-name anchor, instead of calling `fail(...)` immediately, push a `PendingRef` and return `no_schema`.
   - At the start of `finish()` (before `finalize_resources()`), set `defer_unresolved_refs_ = false` and drain `pending_refs_` in an index loop (since compiling a newly resolved target can queue more refs):
     - Resolve each `PendingRef` now that all entries' subtrees have been discovered; write the resulting `SchemaId` (and dynamic dispatch flags/anchor text if `is_dynamic`) directly into `schema_.nodes_[pending.owner_node]`.
     - If still unresolved, fail with `ErrorCode::unresolved_reference` and message including `"anchors and $id resources are only searched in compiled schema subtrees"`.

- [ ] **Step 4: Build and run ALL tests (including conformance if configured)**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/schema/compiler.hpp src/schema/compiler.cpp src/schema/detail/compiler_resources.cpp src/schema/detail/compiler_references.cpp tests/test_schema_resources.cpp
git commit -m "feat(schema): add subtree-scoped lazy discovery and order-independent pending refs"
```

---

### Task 6: Schema Type Introspection (`inspect.hpp`, D6)

**Files:**
- Create: `include/oascpp/schema/inspect.hpp`
- Create: `src/schema/inspect.cpp`
- Modify: `CMakeLists.txt` (add `src/schema/inspect.cpp`)
- Modify: `include/oascpp/schema/schema.hpp` (include `<oascpp/schema/inspect.hpp>`)
- Create: `tests/test_schema_inspect.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_schema_inspect.cpp`)

- [ ] **Step 1: Write failing tests in `tests/test_schema_inspect.cpp`**

Create `tests/test_schema_inspect.cpp` covering every row of the Spec D6 rule table:

```cpp
#include <gtest/gtest.h>

#include <oascpp/schema/inspect.hpp>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaInspect, basic_types_and_boolean_schemas) {
  const auto int_s = js::Schema::compile(make_document(Json::object({{"type", "integer"}}))).value();
  const js::TypeHint int_h = js::type_hint(int_s.compiled(), int_s.compiled().root());
  EXPECT_EQ(int_h.possible_types, js::type_bit_integer);
  EXPECT_FALSE(int_h.nullable);
  EXPECT_FALSE(int_h.never);

  const auto nullable_s = js::Schema::compile(make_document(Json::object({{"type", Json::array({"integer", "null"})}}))).value();
  const js::TypeHint null_h = js::type_hint(nullable_s.compiled(), nullable_s.compiled().root());
  EXPECT_EQ(null_h.possible_types, static_cast<std::uint8_t>(js::type_bit_integer | js::type_bit_null));
  EXPECT_TRUE(null_h.nullable);

  const auto false_s = js::Schema::compile(make_document(Json(false))).value();
  EXPECT_TRUE(js::type_hint(false_s.compiled(), false_s.compiled().root()).never);

  const auto true_s = js::Schema::compile(make_document(Json(true))).value();
  const js::TypeHint true_h = js::type_hint(true_s.compiled(), true_s.compiled().root());
  EXPECT_EQ(true_h.possible_types, 0u);
  EXPECT_FALSE(true_h.never);
}

TEST(OascppSchemaInspect, composition_ref_enum_const_and_cycles) {
  const auto allof = js::Schema::compile(make_document(Json::object({
      {"allOf", Json::array({
          Json::object({{"type", Json::array({"number", "string"})}}),
          Json::object({{"type", "integer"}}),
      })},
  }))).value();
  EXPECT_EQ(js::type_hint(allof.compiled(), allof.compiled().root()).possible_types, js::type_bit_integer);

  const auto anyof = js::Schema::compile(make_document(Json::object({
      {"anyOf", Json::array({
          Json::object({{"type", "integer"}}),
          Json::object({{"type", "string"}}),
      })},
  }))).value();
  EXPECT_EQ(js::type_hint(anyof.compiled(), anyof.compiled().root()).possible_types,
            static_cast<std::uint8_t>(js::type_bit_integer | js::type_bit_string));

  const auto enum_s = js::Schema::compile(make_document(Json::object({
      {"enum", Json::array({1, "a", nullptr})},
  }))).value();
  const js::TypeHint enum_h = js::type_hint(enum_s.compiled(), enum_s.compiled().root());
  EXPECT_EQ(enum_h.possible_types, static_cast<std::uint8_t>(js::type_bit_integer | js::type_bit_string | js::type_bit_null));
  EXPECT_TRUE(enum_h.nullable);

  const auto cycle_s = js::Schema::compile(make_document(Json::object({
      {"$defs", Json::object({{"loop", Json::object({{"$ref", "#/$defs/loop"}})}})},
      {"$ref", "#/$defs/loop"},
  }))).value();
  const js::TypeHint cycle_h = js::type_hint(cycle_s.compiled(), cycle_s.compiled().root());
  EXPECT_EQ(cycle_h.possible_types, 0u);
  EXPECT_FALSE(cycle_h.never);
}

TEST(OascppSchemaInspect, collects_property_and_item_schemas) {
  const auto obj_s = js::Schema::compile(make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({{"id", Json::object({{"type", "integer"}})}})},
      {"additionalProperties", Json::object({{"type", "string"}})},
  }))).value();
  const auto id_schemas = js::property_schemas(obj_s.compiled(), obj_s.compiled().root(), "id");
  ASSERT_EQ(id_schemas.size(), 1u);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), id_schemas[0]).possible_types, js::type_bit_integer);

  const auto other_schemas = js::property_schemas(obj_s.compiled(), obj_s.compiled().root(), "other");
  ASSERT_EQ(other_schemas.size(), 1u);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), other_schemas[0]).possible_types, js::type_bit_string);

  const auto arr_s = js::Schema::compile(make_document(Json::object({
      {"prefixItems", Json::array({Json::object({{"type", "boolean"}})})},
      {"items", Json::object({{"type", "number"}})},
  }))).value();
  const auto item0 = js::item_schemas(arr_s.compiled(), arr_s.compiled().root(), 0);
  ASSERT_EQ(item0.size(), 1u);
  EXPECT_EQ(js::type_hint(arr_s.compiled(), item0[0]).possible_types, js::type_bit_boolean);

  const auto item1 = js::item_schemas(arr_s.compiled(), arr_s.compiled().root(), 1);
  ASSERT_EQ(item1.size(), 1u);
  EXPECT_EQ(js::type_hint(arr_s.compiled(), item1[0]).possible_types, js::type_bit_number);
}

}  // namespace
```

Add `test_schema_inspect.cpp` to `tests/CMakeLists.txt` and `src/schema/inspect.cpp` to `CMakeLists.txt`.

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`include/oascpp/schema/inspect.hpp` not found).

- [ ] **Step 3: Implement `include/oascpp/schema/inspect.hpp` and `src/schema/inspect.cpp`**

Create `include/oascpp/schema/inspect.hpp`:

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <oascpp/schema/compiled_schema.hpp>
#include <string_view>
#include <vector>

namespace oascpp::schema {

struct TypeHint {
  std::uint8_t possible_types = 0;  // TypeBit mask; 0 means "unknown / any"
  bool nullable = false;            // convenience: (possible_types & type_bit_null) != 0
  bool never = false;               // schema is unsatisfiable (e.g. boolean `false`)
};

[[nodiscard]] TypeHint type_hint(const CompiledSchema& schema, SchemaId id);

[[nodiscard]] std::vector<SchemaId> property_schemas(const CompiledSchema& schema, SchemaId id,
                                                     std::string_view name);

[[nodiscard]] std::vector<SchemaId> item_schemas(const CompiledSchema& schema, SchemaId id, std::size_t index);

}  // namespace oascpp::schema
```

Implement `src/schema/inspect.cpp`:
- Represent `kAllTypes = type_bit_null | type_bit_boolean | type_bit_object | type_bit_array | type_bit_number | type_bit_string | type_bit_integer`.
- Helper `intersect_masks(std::uint8_t a, std::uint8_t b)`:
  - When `a` has `type_bit_number` and `b` has `type_bit_integer` (or vice versa), remember `integer` is a subset of `number`, so expand `type_bit_number` to `(type_bit_number | type_bit_integer)` before `&` if the other side has `type_bit_integer`!
  - Specifically:
    ```cpp
    std::uint8_t intersect_types(std::uint8_t a, std::uint8_t b) noexcept {
      if (a == 0) return b;
      if (b == 0) return a;
      const std::uint8_t a_eff = (a & type_bit_number) != 0 ? static_cast<std::uint8_t>(a | type_bit_integer) : a;
      const std::uint8_t b_eff = (b & type_bit_number) != 0 ? static_cast<std::uint8_t>(b | type_bit_integer) : b;
      return static_cast<std::uint8_t>(a_eff & b_eff);
    }
    ```
- `intersect_hints(a, b)`: if either is `never`, return `{0, false, true}`; else intersect `possible_types`, if both were constrained (`!= 0`) and intersection is `0`, return `{0, false, true}`; set `nullable = (res & type_bit_null) != 0`.
- `union_hints(a, b)`: if `a.never`, return `b`; if `b.never`, return `a`; if either `possible_types == 0`, return `{0, false, false}` (any); else `a.possible_types | b.possible_types`.
- Use an active `std::vector<SchemaId> visiting` stack to terminate cycles (revisited `SchemaId` returns `{0, false, false}`).
- Implement every construct from the Spec D6 table: `schema_flag_false`, `type`, `ref`, `dynamic_ref` (static fallback), `all_of`, `any_of`, `one_of`, `if`/`then`/`else` (missing branch = any), `enum`, `const`, ignore `not`.
- Implement `property_schemas` and `item_schemas` with cycle protection and deduplication of returned `SchemaId`s.
- Include `<oascpp/schema/inspect.hpp>` in `include/oascpp/schema/schema.hpp`.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt tests/CMakeLists.txt include/oascpp/schema/inspect.hpp include/oascpp/schema/schema.hpp src/schema/inspect.cpp tests/test_schema_inspect.cpp
git commit -m "feat(schema): add static schema type introspection (inspect.hpp)"
```

---

### Task 7: Annotation-Only Extension Vocabularies & OAS 3.1 Base Vocabulary (D7)

**Files:**
- Modify: `include/oascpp/schema/compiler.hpp` (add `ExtensionVocabulary`, `CompileOptions::extension_vocabularies`)
- Modify: `include/oascpp/schema/compiled_schema.hpp` (add `CompiledSchema::keyword_value(SchemaId, std::string_view)`)
- Modify: `src/schema/compiler.cpp`, `src/schema/detail/compiler_resources.cpp`, `src/schema/detail/compiler_keyword_object_composition.cpp`
- Create: `tests/test_schema_extensions.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_schema_extensions.cpp`)

- [ ] **Step 1: Write failing tests in `tests/test_schema_extensions.cpp`**

Create `tests/test_schema_extensions.cpp`:

```cpp
#include <gtest/gtest.h>

#include <memory>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaExtensions, captures_oas31_base_vocabulary_keywords_and_emits_annotations) {
  const auto doc = make_document(Json::object({
      {"$schema", "https://spec.openapis.org/oas/3.1/dialect/base"},
      {"type", "object"},
      {"discriminator", Json::object({{"propertyName", "petType"}})},
      {"xml", Json::object({{"name", "pet"}})},
      {"externalDocs", Json::object({{"url", "https://example.com/docs"}})},
      {"example", Json::object({{"petType", "cat"}})},
  }));

  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  const auto compiled = js::Schema::compile(doc, opts);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  const js::CompiledSchema& graph = compiled.value().compiled();
  const oascpp::ValueView disc = graph.keyword_value(graph.root(), "discriminator");
  ASSERT_TRUE(disc.is_object());
  EXPECT_EQ(disc.find("propertyName").as_string(), "petType");
  EXPECT_TRUE(graph.keyword_value(graph.root(), "xml").is_object());
  EXPECT_TRUE(graph.keyword_value(graph.root(), "externalDocs").is_object());
  EXPECT_TRUE(graph.keyword_value(graph.root(), "example").is_object());
  EXPECT_FALSE(graph.keyword_value(graph.root(), "nonexistent").valid());

  js::ValidationOptions vopts;
  vopts.output_format = js::OutputFormat::basic;
  const auto eval = compiled.value().evaluate(make_document(Json::object({{"petType", "cat"}})).root(), vopts);
  ASSERT_TRUE(eval.ok());
  bool saw_disc = false;
  for (const auto& ann : eval.annotations) {
    if (ann.keyword == "discriminator") saw_disc = true;
  }
  EXPECT_TRUE(saw_disc);
}

TEST(OascppSchemaExtensions, accepts_registered_required_extension_vocabulary_and_rejects_unregistered) {
  js::SchemaRegistry registry;
  auto meta = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/meta-ext"},
      {"$vocabulary", Json::object({
          {"https://json-schema.org/draft/2020-12/vocab/core", true},
          {"https://json-schema.org/draft/2020-12/vocab/validation", true},
          {"https://example.com/vocab/custom", true},
      })},
  })));
  ASSERT_TRUE(registry.add("https://example.com/meta-ext", meta).has_value());

  const auto doc = make_document(Json::object({
      {"$schema", "https://example.com/meta-ext"},
      {"type", "string"},
      {"x-owner", "platform"},
  }));

  // Without registration -> unsupported_dialect.
  js::CompileOptions fail_opts;
  fail_opts.dialect = js::Dialect::auto_detect;
  fail_opts.registry = &registry;
  const auto failed = js::Schema::compile(doc, fail_opts);
  EXPECT_FALSE(failed.has_value());
  EXPECT_EQ(failed.error().code, ErrorCode::unsupported_dialect);

  // With registration -> succeeds and captures `x-owner`.
  js::CompileOptions ok_opts = fail_opts;
  ok_opts.extension_vocabularies.push_back({"https://example.com/vocab/custom", {"x-owner"}});
  const auto compiled = js::Schema::compile(doc, ok_opts);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oascpp::ValueView owner = compiled.value().compiled().keyword_value(compiled.value().compiled().root(), "x-owner");
  ASSERT_TRUE(owner.is_string());
  EXPECT_EQ(owner.as_string(), "platform");
}

}  // namespace
```

Add `test_schema_extensions.cpp` to `tests/CMakeLists.txt`.

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`extension_vocabularies` and `keyword_value` do not exist).

- [ ] **Step 3: Implement extension vocabularies and `CompiledSchema::keyword_value`**

1. In `include/oascpp/schema/compiler.hpp`, add to `CompileOptions`:
   ```cpp
   struct ExtensionVocabulary {
     std::string uri;
     std::vector<std::string> keywords;
   };
   std::vector<ExtensionVocabulary> extension_vocabularies;
   ```
2. In `SchemaCompiler` constructor, populate an internal `std::vector<ExtensionVocabulary> all_extension_vocabularies_` starting with the built-in OAS 3.1 base vocabulary:
   `{"https://spec.openapis.org/oas/3.1/vocab/base", {"discriminator", "xml", "externalDocs", "example"}}`, followed by `options_.extension_vocabularies`.
3. Track `std::vector<std::vector<std::size_t>> resource_ext_vocabs_;` (per `ResourceId`, indices into `all_extension_vocabularies_`):
   - When `resource.dialect == Dialect::openapi31`, automatically activate index `0` (OAS 3.1 base).
   - In `load_meta_schema_vocabularies`: if `vocabulary_bit(member.key()) == vocab_none`, search `all_extension_vocabularies_` for a matching URI. If found, activate it on the resource (whether `member` is `true` or `false`) instead of failing! Only fail `unsupported_dialect` when `required == true` and it matches neither standard nor registered extension vocabularies.
4. In `SchemaCompiler::read_metadata` (`src/schema/detail/compiler_keyword_object_composition.cpp`): after capturing standard `meta_data` and `content` keywords, iterate active extension vocabulary indices for `active_resource_` and capture each keyword via `capture(keyword.c_str())`.
5. In `include/oascpp/schema/compiled_schema.hpp`, add:
   ```cpp
   [[nodiscard]] ValueView keyword_value(SchemaId id, std::string_view keyword) const noexcept {
     if (!contains(id)) {
       return ValueView();
     }
     const SchemaNode& n = nodes_[id];
     for (std::uint32_t i = 0; i < n.annotations.count; ++i) {
       const AnnotationEntry& entry = annotation_at(n.annotations, i);
       if (text(entry.key_off, entry.key_len) == keyword) {
         return value_view(entry.value);
       }
     }
     return ValueView();
   }
   ```

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add tests/CMakeLists.txt tests/test_schema_extensions.cpp include/oascpp/schema/compiler.hpp include/oascpp/schema/compiled_schema.hpp src/schema/compiler.cpp src/schema/detail/compiler_resources.cpp src/schema/detail/compiler_keyword_object_composition.cpp
git commit -m "feat(schema): add annotation-only extension vocabularies and OAS 3.1 base vocab"
```

---

### Task 8: Direction-Aware `readOnly` / `writeOnly` Enforcement (D8)

**Files:**
- Modify: `include/oascpp/error.hpp:54-62,144-156` (add `object_read_only_property`, `object_write_only_property` + `to_string`)
- Modify: `include/oascpp/schema/compiled_schema.hpp` (add `has_access_keywords_` + `has_access_keywords()`)
- Modify: `include/oascpp/schema/validator.hpp` (add `AccessMode` enum and `ValidationOptions::access_mode`)
- Modify: `src/schema/detail/compiler_keyword_object_composition.cpp` (set `schema_.has_access_keywords_ = true` when `readOnly` or `writeOnly` is captured)
- Modify: `src/schema/detail/validation_run.hpp`, `src/schema/validator.cpp`, `src/schema/detail/validator_helpers.cpp`, `src/schema/detail/validator_object.cpp`
- Test: `tests/test_schema_extensions.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_schema_extensions.cpp`**

Append to `tests/test_schema_extensions.cpp`:

```cpp
TEST(OascppSchemaExtensions, enforces_read_only_and_write_only_by_access_mode) {
  const auto doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
          {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
          {"password", Json::object({{"type", "string"}, {"writeOnly", true}})},
          {"name", Json::object({{"type", "string"}})},
      })},
  }));
  const auto compiled = js::Schema::compile(doc);
  ASSERT_TRUE(compiled.has_value());

  const auto with_id = make_document(Json::object({{"id", 1}, {"name", "a"}}));
  const auto with_pw = make_document(Json::object({{"password", "secret"}, {"name", "a"}}));

  // AccessMode::none (default) allows both.
  EXPECT_TRUE(compiled.value().validate(with_id.root()).ok());
  EXPECT_TRUE(compiled.value().validate(with_pw.root()).ok());

  // Request rejects readOnly, allows writeOnly.
  js::ValidationOptions req_opts;
  req_opts.access_mode = js::AccessMode::request;
  const auto req_id = compiled.value().validate(with_id.root(), req_opts);
  EXPECT_FALSE(req_id.ok());
  EXPECT_EQ(req_id.first_error_code(), ErrorCode::object_read_only_property);
  EXPECT_EQ(req_id.first_error()->instance_path.to_string(), "/id");
  EXPECT_TRUE(compiled.value().validate(with_pw.root(), req_opts).ok());

  // Response rejects writeOnly, allows readOnly.
  js::ValidationOptions resp_opts;
  resp_opts.access_mode = js::AccessMode::response;
  const auto resp_pw = compiled.value().validate(with_pw.root(), resp_opts);
  EXPECT_FALSE(resp_pw.ok());
  EXPECT_EQ(resp_pw.first_error_code(), ErrorCode::object_write_only_property);
  EXPECT_EQ(resp_pw.first_error()->instance_path.to_string(), "/password");
  EXPECT_TRUE(compiled.value().validate(with_id.root(), resp_opts).ok());
}

TEST(OascppSchemaExtensions, rolls_back_read_only_inside_failed_anyof_branch) {
  const auto doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
          {"field", Json::object({
              {"anyOf", Json::array({
                  Json::object({{"type", "integer"}, {"readOnly", true}}),
                  Json::object({{"type", "string"}}),
              })},
          })},
      })},
  }));
  const auto compiled = js::Schema::compile(doc);
  ASSERT_TRUE(compiled.has_value());

  js::ValidationOptions req_opts;
  req_opts.access_mode = js::AccessMode::request;
  // String matches the second branch (not readOnly); first branch failed and rolled back.
  EXPECT_TRUE(compiled.value().validate(make_document(Json::object({{"field", "ok"}})).root(), req_opts).ok());
  // Integer matches the first branch (readOnly: true) -> rejected.
  const auto res = compiled.value().validate(make_document(Json::object({{"field", 5}})).root(), req_opts);
  EXPECT_FALSE(res.ok());
  EXPECT_EQ(res.first_error_code(), ErrorCode::object_read_only_property);
}
```

- [ ] **Step 2: Build to verify failure**

Run: `cmake --build build`
Expected: FAIL (`AccessMode`, `object_read_only_property`, `object_write_only_property` not defined).

- [ ] **Step 3: Implement `ErrorCode` additions, `AccessMode`, and transactional enforcement**

1. In `include/oascpp/error.hpp`:
   - Append `object_read_only_property,` and `object_write_only_property,` right after `object_unevaluated_property,` (before `composition_all_of,`) — or right after `composition_if_then_else,` (end of schema keyword group, before `route_not_found,`). Add both cases to `to_string(ErrorCode)`.
2. In `include/oascpp/schema/validator.hpp`:
   ```cpp
   enum class AccessMode : std::uint8_t {
     none = 0,
     request = 1,
     response = 2,
   };
   ```
   Add `AccessMode access_mode = AccessMode::none;` to `ValidationOptions`.
3. In `include/oascpp/schema/compiled_schema.hpp`:
   - Add `bool has_access_keywords_ = false;` and `[[nodiscard]] bool has_access_keywords() const noexcept { return has_access_keywords_; }`.
4. In `src/schema/detail/compiler_keyword_object_composition.cpp` (`read_metadata`):
   - When capturing `"readOnly"` or `"writeOnly"` with a boolean `true` value, set `schema_.has_access_keywords_ = true;`.
5. In `src/schema/detail/validation_run.hpp` and `src/schema/validator.cpp`:
   - Add helper `bool collect_access_annotations() const noexcept { return options_.access_mode != AccessMode::none && schema_.has_access_keywords(); }`.
   - In `emit_node_annotations`:
     - If `collect_annotations()`, emit all node annotations (unchanged).
     - Else if `collect_access_annotations()`, emit ONLY `"readOnly"` and `"writeOnly"` entries (zero overhead when `access_mode == none` or `!has_access_keywords()`).
   - In `check_node`: call `emit_node_annotations(node, instance)` when `collect_annotations() || collect_access_annotations()`.
   - In `ValidationRun::check_member` (`src/schema/detail/validator_helpers.cpp`):
     - Record `const std::size_t member_checkpoint = annotations_.size();` before `check(id, value, path)`.
     - If `ok && collect_access_annotations()`, scan `annotations_[member_checkpoint .. annotations_.size())` for `ann.instance_index == value.index()` where `ann.keyword == (options_.access_mode == AccessMode::request ? "readOnly" : "writeOnly")` and `schema_.value_view(std::get<DocumentRef>(ann.value.data))` is boolean `true`:
       - Emit error at `path` (which already has `name` pushed!) with `object_read_only_property` or `object_write_only_property`, set `ok = false`, and break.
   - Add `"readOnly"` / `"writeOnly"` mappings to `keyword_for_error()` in `src/schema/detail/validator_helpers.cpp`.

- [ ] **Step 4: Build and run tests**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed out of 1`

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/error.hpp include/oascpp/schema/compiled_schema.hpp include/oascpp/schema/validator.hpp src/schema/detail/compiler_keyword_object_composition.cpp src/schema/detail/validation_run.hpp src/schema/validator.cpp src/schema/detail/validator_helpers.cpp tests/test_schema_extensions.cpp
git commit -m "feat(schema): add direction-aware readOnly and writeOnly enforcement"
```

---

### Task 9: Version Bump (`0.4.0`), Docs, Conformance & Sanitizer Verification

**Files:**
- Modify: `CMakeLists.txt:4` (`VERSION 0.4.0`)
- Modify: `include/oascpp/version.hpp:8-11` (`0.4.0`)
- Modify: `README.md` (document `SchemaCompileSession`, `validate(SchemaId, ...)`, `default_dialect`, `inspect.hpp`, extension vocabularies, `AccessMode`, `OASCPP_ENABLE_SANITIZERS`)

- [ ] **Step 1: Bump version to `0.4.0` and update `README.md`**

Update `CMakeLists.txt` (`VERSION 0.4.0`), `include/oascpp/version.hpp` (`OASCPP_VERSION_MINOR 4`, `OASCPP_VERSION_STRING "0.4.0"`), and `README.md` with concise documentation of all Phase 0 features.

- [ ] **Step 2: Run standard unit + conformance tests**

Run:
```bash
cmake -S . -B build -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_CONFORMANCE_TESTS=ON -DOASCPP_ENABLE_WARNINGS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```
Expected: Zero compiler warnings; `oascpp_tests` and `oascpp_conformance_tests` pass at 100% (unchanged skip allowlist). Record wall time of `./build/tests/oascpp_conformance_tests`.

- [ ] **Step 3: Run ASan + UBSan build**

Run:
```bash
cmake -S . -B build-asan -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_CONFORMANCE_TESTS=ON -DOASCPP_ENABLE_WARNINGS=ON -DOASCPP_ENABLE_SANITIZERS=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```
Expected: Both `oascpp_tests` and `oascpp_conformance_tests` pass under ASan + UBSan with zero leaks or UB reports. Clean up `build-asan` afterwards (`rm -rf build-asan`).

- [ ] **Step 4: Commit**

```bash
git add CMakeLists.txt include/oascpp/version.hpp README.md
git commit -m "chore: bump version to 0.4.0 and document Phase 0 schema foundations"
```
