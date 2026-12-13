# Phase 2: Encapsulation and 1.0 API/ABI Freeze Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Encapsulate internal SoA schema storage and compiler passes behind clean public facades (`SchemaView`, pimpl'd `SchemaCompileSession`, read-only `ValidationResult`, shared-ownership `CompiledSchema`, non-throwing `DocumentBuilder::try_*`, and cleaned-up error codes + unified `max_depth`), preparing `oascpp` for a stable 1.0 API/ABI.

**Architecture:** Move `SchemaCompiler` pass declarations to `src/schema/detail/compiler_impl.hpp` and pimpl `SchemaCompileSession`. Switch `CompiledSchema` to own all documents (including index 0 root) via `std::shared_ptr<const ParsedDocument>`. Hide SoA structs and pool accessors behind `schema/detail/graph.hpp` + `detail::GraphAccess` while exposing a read-only `SchemaView` facade and `schema::default_value()`. Hide `ValidationResult` mutators behind `oascpp::detail::ValidationResultAccess`, add non-throwing `DocumentBuilder::try_append*`, and replace `schema_invalid` depth errors with `ErrorCode::max_depth_exceeded`.

**Tech Stack:** C++17, CMake + Ninja, GoogleTest (`oascpp_tests` + `oascpp_conformance_tests`), Google Benchmark (`oascpp_benchmarks`).

---

## Tasks

### Task 1: Error Code Cleanup, `max_depth_exceeded`, and Unified Default `max_depth`
- **Files:** `include/oascpp/error.hpp`, `include/oascpp/schema/validator.hpp`, `src/schema/validator.cpp`, `src/schema/compiler.cpp`, `src/openapi/detail/compiler_references.cpp`, `tests/test_error.cpp`, `tests/test_schema.cpp`.
- Remove dead out-of-scope HTTP runtime codes (`method_not_allowed`, `request_body_invalid`, `response_body_invalid`, `security_unsatisfied`) from `ErrorCode` and `to_string(ErrorCode)` (retain `parameter_missing` and `parameter_invalid` for Phase 3).
- Add `ErrorCode::max_depth_exceeded` + `to_string` case `"max_depth_exceeded"`.
- Emit `ErrorCode::max_depth_exceeded` when `depth_ >= options_.max_depth` in `src/schema/validator.cpp`, `src/schema/compiler.cpp`, and `src/openapi/detail/compiler_references.cpp`.
- Unify default `ValidationOptions::max_depth` to `256` (matching `schema::CompileOptions` and `openapi::CompileOptions`).
- Update `tests/test_error.cpp` and add `max_depth_exceeded` tests in `tests/test_schema.cpp`.

### Task 2: Read-Only `ValidationResult` via `detail::ValidationResultAccess`
- **Files:** `include/oascpp/error.hpp`, `src/core/error.cpp`, `include/oascpp/binding/detail/decode_helpers.hpp`, `src/schema/validator.cpp`, `src/schema/detail/validator_helpers.cpp`, `src/schema/detail/validator_number_string_array.cpp`, `src/schema/detail/validator_object.cpp`, `src/schema/detail/validator_unevaluated.cpp`, `src/openapi/document.cpp`, `tests/test_error.cpp`, `tests/test_result.cpp`.
- Make `ValidationResult` mutators (`add_error`, `mark_invalid`, `mark_incomplete`, `add`, `clear`, `reserve`) `private`.
- Add `struct detail::ValidationResultAccess` (declared friend of `ValidationResult`) with inline static forwarding helpers (`add_error`, `mark_invalid`, `mark_incomplete`, `add`, `clear`, `reserve`) for internal engine layers and unit tests.

### Task 3: Non-Throwing `DocumentBuilder::try_append` / `try_append_member`
- **Files:** `include/oascpp/document_builder.hpp`, `src/core/document_builder.cpp`, `tests/test_value.cpp`.
- Include `<oascpp/result.hpp>` in `document_builder.hpp`.
- Add `[[nodiscard]] Result<void> try_append(NodeId parent, NodeId child);` and `[[nodiscard]] Result<void> try_append_member(NodeId parent, std::string_view key, NodeId child);` that validate links and return `Error{ErrorCode::invalid_value / invalid_type, ...}` instead of throwing.
- Keep `append(...)` and `append_member(...)` as throwing wrappers preserving existing exception types (`std::out_of_range`, `std::invalid_argument`, `std::logic_error`).
- Add tests in `tests/test_value.cpp` verifying `try_append` and `try_append_member` on valid and invalid inputs.

### Task 4: `CompiledSchema` Shared-Ownership and Remove Dead `add_entry` `base_uri`
- **Files:** `include/oascpp/schema/compiled_schema.hpp`, `include/oascpp/schema/compiler.hpp`, `include/oascpp/schema/schema.hpp`, `src/schema/compiler.cpp`, `src/schema/schema.cpp`, `src/openapi/compiler.cpp`, `examples/petstore/main.cpp`, `tests/test_schema_session.cpp`, `tests/test_schema_resources.cpp`, `tests/test_binding.cpp`, `tests/test_static_binding.cpp`.
- Replace `CompiledSchema::documents_` (`vector<const ParsedDocument*>`) + `owned_external_documents_` with a single `std::vector<std::shared_ptr<const ParsedDocument>> documents_;`.
- `SchemaCompileSession` constructors accept `std::shared_ptr<const ParsedDocument>` and `ParsedDocument` (by value, wrapped via `std::make_shared`).
- Remove dead `std::string_view base_uri = {}` parameter from `SchemaCompileSession::add_entry(DocumentRef location)`.
- `compile_schema` accepts `(std::shared_ptr<const ParsedDocument> document, ValueView root, ...)` and `(ParsedDocument document, ...)` (root = `document.root()`).
- Add lifetime test proving `CompiledSchema` safely outlives the original `ParsedDocument` scope.

### Task 5: `SchemaCompiler` Pimpl (`compiler.hpp` Cleanup)
- **Files:** `src/schema/detail/compiler_impl.hpp` (new), `include/oascpp/schema/compiler.hpp`, `src/schema/compiler.cpp`, `src/schema/detail/compiler_*.cpp`.
- Move `class SchemaCompiler` out of `include/oascpp/schema/compiler.hpp` into `src/schema/detail/compiler_impl.hpp`.
- Convert `SchemaCompileSession` to pimpl (`std::unique_ptr<detail::SessionImpl> impl_;`) with out-of-line destructor and move constructor/assignment.
- Public `include/oascpp/schema/compiler.hpp` exposes only `ExtensionVocabulary`, `CompileOptions`, `SchemaCompileSession`, and `compile_schema`.

### Task 6: `CompiledSchema` Facade (`SchemaView`), `schema/detail/graph.hpp`, `noexcept` Accessors, and Final Verification
- **Files:** `include/oascpp/schema/detail/graph.hpp` (new), `include/oascpp/schema/compiled_schema.hpp`, `include/oascpp/schema/inspect.hpp`, `src/schema/inspect.cpp`, `src/schema/detail/*.cpp`, `src/schema/validator.cpp`, `src/schema/compiler.cpp`, `include/oascpp/binding/detail/decode_helpers.hpp`, `tests/test_schema_session.cpp`, `tests/test_schema_resources.cpp`, `tests/test_schema_inspect.cpp`, `README.md`.
- Move SoA data types (`SchemaRun`, `MemberEntry`, `NameEntry`, `DependentEntry`, `AnnotationEntry`, `SchemaResource`, `SchemaNode`, `SchemaFlag`, `Keyword`, `has_keyword`) into `include/oascpp/schema/detail/graph.hpp`.
- Move `CompiledSchema` low-level pool accessors (`node`, `resource`, `text`, `member_at`, `name_at`, `dependent_at`, `annotation_at`, `subschema_at`, `value_at`, `const_value`, `resource_uri`, `schema_path`, `key`, `name`) to `private` + `friend struct detail::GraphAccess;`.
- Make `CompiledSchema::entry(std::size_t index) const noexcept` return `no_schema` on out-of-range (no `std::out_of_range`).
- Add read-only `SchemaView` (`valid`, `id`, `dialect`, `schema_path`, `types`, `property`, `item`, `default_value`, `title`, `description`, `keyword`, `source`) and `CompiledSchema::view(SchemaId)` / `root_view()`.
- Expose `schema::default_value(const CompiledSchema&, SchemaId) noexcept` in `inspect.hpp` and use it in `decode_helpers.hpp` (eliminating `SchemaNode` usage from `include/oascpp/binding/`).
- Update tests and `README.md` (`-fno-exceptions` support boundary), verify CTest 4/4, ASan+UBSan, `-fno-rtti`, and Release Google Benchmark (`0 allocs/op`).
