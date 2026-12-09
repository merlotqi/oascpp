# JSON Schema 2020-12 Full Conformance & Extensible Annotation Architecture Design

**Date:** 2026-12-10  
**Status:** Ready for Review  
**Target Version:** `oascpp` 0.4.0 (Phase A of Roadmap)

---

## 1. Context and Goals

`oascpp` (v0.3.0) currently provides a zero-dependency C++17 arena value model (`ParsedDocument`, `ValueView`), a flat Structure-of-Arrays (SoA) JSON Schema compiler (`SchemaCompiler` -> `CompiledSchema`), an interpreter (`Validator`), a header-only C++ struct decoder (`Bindings`), and an optional `nlohmann/json` adapter.

To establish a production-grade foundation for full OpenAPI 3.1 / 3.0 document and HTTP exchange validation in future phases, Phase A completes **full JSON Schema Draft 2020-12 conformance** and upgrades the engine with an **extensible, multi-document, annotation-first architecture**.

### Goals

1. **Multi-document resolution & URI resources**: Support RFC 3986 URI resolution, embedded `$id` schema resources, `$anchor`, `$dynamicAnchor`, `$dynamicRef` dynamic scope, and external `$ref` via a synchronous, zero-I/O `SchemaRegistry` and `DocumentLoader` seam.
2. **Full generic Annotation engine & Standard Output Format**: Implement a flat, transactionally rolled-back annotation log supporting `unevaluatedProperties`, `unevaluatedItems`, metadata/content annotations, and JSON Schema 2020-12 Standard Output Format (`flag`, `basic`, `detailed`)—designed to be reused directly by future OpenAPI layers (`default`, `readOnly`, `writeOnly`, `deprecated`, `discriminator`, custom vocabularies).
3. **2020-12 keyword & dialect completeness**: Add `$schema` auto-detection, `$vocabulary` recognition and enforcement, exact/safe `multipleOf` arithmetic, `format` annotation-by-default semantics (with opt-in assertion mode), and optional opt-in headers for `std::regex` and standard RFC formats while keeping the core static library free of `<regex>` and third-party dependencies.
4. **Hot-path hardening**: Eliminate per-node heap allocations for `ErrorPath` during error-free validation and enable strict compiler warnings on the core `oascpp` target.
5. **Official conformance verification**: Integrate the official `json-schema-org/JSON-Schema-Test-Suite` (`draft2020-12`) via CMake, achieving **100% pass rate on all required tests** and explicit, transparent tracking of optional test groups.

### Non-Goals (Deferred to Later Phases)

- OpenAPI 3.0/3.1 document structural model, path templating, parameter serialization, and request/response pipelines (Phases B & C).
- Built-in HTTP or filesystem I/O inside the core library (users inject `DocumentLoader`).
- Arbitrary-precision big-integer/big-decimal arithmetic beyond 64-bit integers and IEEE 754 `double`.
- Full Draft 4 / Draft 7 / OpenAPI 3.0 dialect enablement (handled in Phase B, though the dialect/vocabulary architecture here prepares directly for it).

---

## 2. Architecture Overview

```
                    +-----------------------+
                    |    SchemaRegistry     |  (pre-registered URI -> ParsedDocument)
                    |   + DocumentLoader    |  (on-demand synchronous callback)
                    +-----------+-----------+
                                |
                                v
+----------------+     +--------+--------+     +----------------------------------+
| ParsedDocument | --> | SchemaCompiler  | --> |          CompiledSchema          |
|  (root + ext)  |     | - URI / $id     |     | - documents_[] (borrowed ptrs)   |
+----------------+     | - Resources     |     | - resources_[] ($id, anchors)    |
                       | - $vocabulary   |     | - nodes_[] (SoA flat graph)      |
                       +-----------------+     | - annotations_pool_ (metadata)   |
                                               +-----------------+----------------+
                                                                 |
                                                                 v
+----------------+                             +-----------------+----------------+
| ValueView      | --------------------------> |           Validator              |
| (instance)     |                             | - dynamic_scope_ (ResourceId[])  |
+----------------+                             | - AnnotationLog (checkpoint/pop) |
                                               | - lazy ErrorPath materialization |
                                               +-----------------+----------------+
                                                                 |
                                                                 v
                                               +----------------------------------+
                                               |   ValidationResult /             |
                                               |   EvaluationResult               |
                                               | - ok(), complete(), errors()     |
                                               | - annotations(), output()        |
                                               +----------------------------------+
```

All core headers remain C++17, exception-free on validation hot paths, and free of `<iostream>`, `<sstream>`, `<regex>`, and third-party dependencies.

---

## 3. Detailed Design

### 3.1 Multi-Document Ownership, URI Resolution, and Schema Resources

#### Document Reference Type
Replace single-document node indices inside `CompiledSchema` with a compact multi-document reference:

```cpp
struct DocumentRef {
  std::uint32_t doc_index = 0;
  std::uint32_t node_index = 0;
};
```

- `CompiledSchema` stores `std::vector<const ParsedDocument*> documents_` where index `0` is always the root document.
- `CompiledSchema::value_at(...)` and `const_value(...)` construct `ValueView(documents_[ref.doc_index], ref.node_index)`.
- `schema::Schema` (the owning wrapper in `include/oascpp/schema/schema.hpp`) stores `std::vector<std::shared_ptr<const ParsedDocument>> documents_` so both the root document and any documents acquired from `SchemaRegistry` or `DocumentLoader` outlive `CompiledSchema`.
- For raw `SchemaCompiler::compile(const ParsedDocument&, ValueView, CompileOptions)` callers, any externally loaded `std::shared_ptr<const ParsedDocument>` is also retained inside `CompiledSchema` via an internal `std::vector<std::shared_ptr<const ParsedDocument>> owned_external_documents_` so callers never face dangling pointers from loader-created documents; only the caller's root `ParsedDocument` remains borrowed as before.

#### `SchemaRegistry` and `DocumentLoader`
Defined in `include/oascpp/schema/registry.hpp` (re-exported by `schema.hpp`):

```cpp
using DocumentLoader =
    std::function<Result<std::shared_ptr<const ParsedDocument>>(std::string_view canonical_uri)>;

class SchemaRegistry {
 public:
  // Registers a document under its canonical URI (fragment stripped).
  // Also indexes any embedded $id resources discovered within the document.
  Result<void> add(std::string_view uri, std::shared_ptr<const ParsedDocument> document);

  [[nodiscard]] std::shared_ptr<const ParsedDocument> find(std::string_view canonical_uri) const;
  [[nodiscard]] bool contains(std::string_view canonical_uri) const;
};
```

`CompileOptions` gains:
- `const SchemaRegistry* registry = nullptr;`
- `DocumentLoader document_loader;`
- `std::string base_uri;` (optional base URI for the root document when it lacks an absolute `$id`).

Resolution order for an external URI (with fragment stripped):
1. Embedded `$id` resources already discovered in currently loaded documents.
2. `options.registry` (if non-null).
3. `options.document_loader` (if provided); loaded documents are cached in the compiler's session table and scanned for embedded `$id` resources.
4. Otherwise fail compilation with `ErrorCode::unresolved_reference`.

#### RFC 3986 URI Module (`src/schema/detail/uri.hpp/.cpp`)
A small, zero-dependency internal utility implementing:
- Parsing into `{scheme, authority, path, query, fragment}`.
- Reference resolution against a base URI (RFC 3986 Section 5.2, including dot-segment removal).
- Canonical URI normalization (stripping empty fragments `#`).
- Percent-decoding for JSON Pointer fragments (e.g., `%20`, `%25`, `%2F`) before RFC 6901 unescaping (`~1`, `~0`).

#### Schema Resource Discovery (`$id`, `$anchor`, `$dynamicAnchor`)
Before compiling nodes from any document, the compiler runs a single iterative pass (`discover_resources(doc_index, root_view, initial_base_uri)`):
- Every schema object with a string `$id` (that does not contain a non-empty fragment in 2020-12) starts a new `SchemaResource`:
  ```cpp
  using ResourceId = std::uint32_t;

  struct SchemaResource {
    ResourceId id = 0;
    std::uint32_t doc_index = 0;
    std::uint32_t root_node_index = 0;
    std::uint32_t uri_off = 0;
    std::uint32_t uri_len = 0;
    // Anchors local to this resource:
    SchemaRun anchors;          // MemberEntry: anchor name -> SchemaId (or deferred node_index)
    SchemaRun dynamic_anchors;  // MemberEntry: dynamic anchor name -> SchemaId
  };
  ```
- Resource discovery respects JSON Schema keyword boundaries: it descends into schema-valued keywords (`$defs`, `definitions`, `properties`, `patternProperties`, `additionalProperties`, `items`, `prefixItems`, `contains`, `allOf`, `anyOf`, `oneOf`, `not`, `if`, `then`, `else`, `dependentSchemas`, `propertyNames`, `unevaluatedProperties`, `unevaluatedItems`, `contentSchema`) and does **not** treat data keywords (`enum`, `const`, `default`, `examples`) as schema resources.
- Each `SchemaNode` stores `ResourceId resource_id` and its `schema_path` relative to its owning resource's root.

#### `$dynamicRef` and Runtime Dynamic Scope
- **Compile time**:
  - Resolve `$dynamicRef` URI against the current node's resource base URI to obtain `(target_resource, fragment)`.
  - If `fragment` is empty or starts with `/`, or if `target_resource` does **not** declare a `$dynamicAnchor` matching `fragment`, `$dynamicRef` has no dynamic dispatch and resolves statically to the target `SchemaId` (identical to `$ref`).
  - If `target_resource` **does** declare a `$dynamicAnchor` matching `fragment`, record on `SchemaNode`:
    - `dynamic_ref` = fallback `SchemaId` (from `target_resource`),
    - `dynamic_anchor_off` / `dynamic_anchor_len` = `fragment`,
    - `schema_flag_dynamic_dispatch` bit set.
- **Runtime (`ValidationRun`)**:
  - Maintain `std::vector<ResourceId> dynamic_scope_`.
  - When entering `check(id, ...)`, if `dynamic_scope_.empty()` or `dynamic_scope_.back() != node.resource_id`, push `node.resource_id` (and pop on exit).
  - When evaluating a node with `Keyword::dynamic_ref`:
    - If `schema_flag_dynamic_dispatch` is set, scan `dynamic_scope_` **from outermost to innermost** (index `0` to `size() - 1`) for the first `SchemaResource` containing a `$dynamicAnchor` matching `dynamic_anchor`. Jump to that `SchemaId`; if none is found, use `node.dynamic_ref`.
    - Otherwise, jump directly to `node.dynamic_ref`.

---

### 3.2 Generic Annotation Engine, Standard Output Format, and `unevaluated*`

#### Flat Transactional Annotation Log (`include/oascpp/schema/output.hpp`)
To support full JSON Schema 2020-12 annotations and Standard Output Format without per-node heap tree allocation on the validation hot path, `ValidationRun` records annotations in a flat vector with `O(1)` checkpoint rollback:

```cpp
enum class OutputFormat : std::uint8_t {
  flag = 0,      // Fastest: collect only annotations required for unevaluated* (skip metadata if unused)
  basic = 1,     // Flat list of all annotations and errors with standard locations
  detailed = 2,  // Hierarchical output tree matching 2020-12 Standard Output Format
};

struct AnnotationValue {
  // Compact variant covering applicator, assertion, and arbitrary metadata annotations:
  // - bool (e.g., items: true, additionalProperties, unevaluatedItems, readOnly, writeOnly, deprecated)
  // - std::size_t (e.g., prefixItems max evaluated index)
  // - std::vector<std::string_view> (evaluated object property names)
  // - std::vector<std::size_t> (evaluated array indices from contains)
  // - DocumentRef (zero-copy view into schema document for default, title, description, examples, format, custom)
  std::variant<bool, std::size_t, std::vector<std::string_view>, std::vector<std::size_t>, DocumentRef> data;
};

struct Annotation {
  std::string_view keyword;
  std::uint32_t instance_index = 0;  // Fast lookup key for unevaluated*
  std::string instance_location;     // Materialized JSON Pointer (populated in basic/detailed)
  std::string keyword_location;      // Dynamic evaluation path
  std::string absolute_keyword_location;
  AnnotationValue value;
};
```

#### Transactional Rollback Semantics
- Before evaluating any subschema `check(id, instance, ...)`, capture `const std::size_t checkpoint = annotations_.size();`.
- If the subschema returns `false` (fails) or is evaluated inside `not`, roll back immediately via `annotations_.resize(checkpoint)`.
- **Composition rules**:
  - `allOf`: evaluate all branches; keep annotations from all branches if `allOf` succeeds (if any branch fails, the parent schema fails and rolls back at its own checkpoint).
  - `anyOf`: evaluate **all** branches (do **not** short-circuit on the first match); each passing branch retains its annotations, each failing branch rolls back to its per-branch checkpoint.
  - `oneOf`: evaluate all branches; if exactly one matches, retain that matching branch's annotations (all failing branches already rolled back); if `!= 1`, roll back all.
  - `not`: evaluate subschema and always roll back its annotations regardless of outcome.
  - `if` / `then` / `else`: if `if` passes, retain `if`'s annotations and evaluate `then`; if `if` fails, roll back `if`'s annotations and evaluate `else`.
  - `dependentSchemas`: for each triggered property, evaluate its schema and retain annotations on success.
- **Fast-path gating**: `CompiledSchema` records `bool has_unevaluated_keywords` during compilation. When `options_.output_format == OutputFormat::flag && !schema_.has_unevaluated_keywords()`, annotation emission is completely skipped (zero overhead).

#### `unevaluatedProperties` and `unevaluatedItems`
Evaluated strictly **after** all other applicator keywords (`$ref`, `$dynamicRef`, `allOf`, `anyOf`, `oneOf`, `if`/`then`/`else`, `dependentSchemas`, `properties`, `patternProperties`, `additionalProperties`, `prefixItems`, `items`, `contains`) on the current `SchemaNode`:
- **`unevaluatedProperties`**:
  - Scan `annotations_[node_checkpoint .. annotations_.size())` for entries with `instance_index == instance.index()`.
  - Collect all property names covered by `properties`, `patternProperties`, `additionalProperties`, and `unevaluatedProperties` annotations.
  - Note: if `patternProperties` was present on a branch and `pattern_matcher` was unavailable, mark the result `incomplete` rather than falsely treating properties as unevaluated.
  - For each member of `instance` not in the covered set, validate against `node.unevaluated_properties`. Record the validated property names in a new `unevaluatedProperties` annotation.
- **`unevaluatedItems`**:
  - Scan `annotations_[node_checkpoint .. annotations_.size())` for entries with `instance_index == instance.index()`.
  - If any annotation for `items` or `unevaluatedItems` has value `true`, all elements are already evaluated.
  - Otherwise compute evaluated indices from `prefixItems` (all indices `0 .. max_index`) and `contains` (explicit matched indices).
  - For each remaining index in `0 .. instance.size() - 1`, validate against `node.unevaluated_items`. If all pass, emit `unevaluatedItems` annotation with value `true`.

#### Standard Output Format (`EvaluationResult` and `OutputNode`)
To keep `include/oascpp/error.hpp` (`ValidationResult`, which is also used by `Bindings` and future OpenAPI layers) completely decoupled from schema-specific types (`DocumentRef`, `Annotation`, `OutputNode`):
- Existing `Validator::validate(ValueView)` and `Schema::validate(ValueView, ...)` remain 100% backward compatible, returning `ValidationResult`.
- Add `Validator::evaluate(ValueView)` and `Schema::evaluate(ValueView, ValidationOptions)` returning `schema::EvaluationResult` (defined in `include/oascpp/schema/output.hpp`), which holds:
  - `ValidationResult validation` (with forwarding helpers `ok()`, `complete()`, `errors()`, `error_count()`, `first_error()`)
  - `std::vector<Annotation> annotations` (populated when `output_format` is `basic` or `detailed`)
  - `std::optional<OutputNode> output` (populated when `output_format` is `detailed`, representing the hierarchical 2020-12 Standard Output Format tree: `valid`, `keyword_location`, `absolute_keyword_location`, `instance_location`, `error`, `annotation`, `errors[]`, `annotations[]`).

---

### 3.3 2020-12 Keywords, Vocabularies, `pattern`/`format`, and Hot-Path Hardening

#### `$schema` Auto-Detection and `$vocabulary`
- Add `Dialect::auto_detect` to `enum class Dialect` (default in `CompileOptions` stays `Dialect::draft2020_12` for backward compatibility). When set to `auto_detect`, inspect root `$schema`:
  - `https://json-schema.org/draft/2020-12/schema` -> `draft2020_12`
  - `https://spec.openapis.org/oas/3.1/dialect/base` -> `openapi31`
  - Custom meta-schemas referenced by `$schema` are resolved via `SchemaRegistry` / `DocumentLoader` to inspect their `$vocabulary` object.
- `$vocabulary` handling:
  - Recognized standard 2020-12 vocabularies:
    - `https://json-schema.org/draft/2020-12/vocab/core`
    - `https://json-schema.org/draft/2020-12/vocab/applicator`
    - `https://json-schema.org/draft/2020-12/vocab/unevaluated`
    - `https://json-schema.org/draft/2020-12/vocab/validation`
    - `https://json-schema.org/draft/2020-12/vocab/meta-data`
    - `https://json-schema.org/draft/2020-12/vocab/format-annotation`
    - `https://json-schema.org/draft/2020-12/vocab/format-assertion`
    - `https://json-schema.org/draft/2020-12/vocab/content`
  - Active vocabularies are stored as a bitmask on `CompiledSchema`. If a meta-schema omits an optional vocabulary (e.g., `validation`), the compiler disables those keywords for that schema. If a meta-schema declares an unknown vocabulary with value `true`, compilation fails with `ErrorCode::unsupported_dialect`.
  - Metadata & content keywords (`title`, `description`, `default`, `deprecated`, `readOnly`, `writeOnly`, `examples`, `contentEncoding`, `contentMediaType`, `contentSchema`) are stored in a compact `SchemaRun` pool (`AnnotationEntry { key_off, key_len, DocumentRef }`) on `SchemaNode`, keeping `SchemaNode` small while enabling full annotation output.

#### Numeric & Keyword Edge Cases
- **`multipleOf`**:
  - When both value and divisor are integers, compute exact 64-bit integer remainder (supporting both signed and unsigned 64-bit ranges without precision loss).
  - When either is real (`double`), handle overflow safely (e.g., `1e308 / 0.123456789` must not overflow to `inf` and falsely pass or fail) and apply scale-aware tolerance for decimal fractions like `0.0075` and `0.0001`.
- **`minContains` / `maxContains`**:
  - Ignored when `contains` is absent on the same schema object.
  - `minContains: 0` succeeds when 0 items match `contains` (and still enforces `maxContains` if present).
- **Boolean vs. numeric equality**:
  - Verify `deep_equal` distinguishes `bool` from `integer`/`real` (`true != 1`, `false != 0`) while treating `1 == 1.0`.

#### `pattern` and `format` Layering
- **Core library (zero `<regex>` dependency)**:
  - `ValidationOptions` gains `bool format_assertion = false;`.
  - When `format_assertion == false` and the schema's vocabulary does not enable `format-assertion`, `format` emits an annotation and does **not** fail or mark the result `incomplete`.
  - When `format_assertion == true` (or `format-assertion` vocabulary is active), `format` invokes `options_.format_checker`; if no checker is provided, the result is marked `incomplete`.
  - `pattern` and `patternProperties` continue to require `options_.pattern_matcher` and mark `incomplete` if applicable without a matcher.
- **Opt-in standard headers** (not compiled into `liboascpp.a`, zero impact on core dependencies):
  - `include/oascpp/schema/std_regex.hpp`: `make_std_regex_matcher()` using `std::regex` (`std::regex_constants::ECMAScript`).
  - `include/oascpp/schema/formats.hpp`: `make_default_format_checker()` implementing pure C++17 validators for `date-time`, `date`, `time`, `duration`, `email`, `hostname`, `ipv4`, `ipv6`, `uuid`, `uri`, `uri-reference`, `json-pointer`, `relative-json-pointer`, and `regex` (using a pluggable regex predicate).

#### Hot-Path & Build Quality Hardening
- **Lazy `ErrorPath` materialization**: Remove unconditional `make_schema_path()` allocation on every `ValidationRun::check()` entry in [validator.cpp](file:///Users/merlot/codes/oascpp/src/schema/validator.cpp#L72). Store a lightweight `std::vector<SchemaId> schema_stack_` and materialize `ErrorPath` only when emitting an error or when `OutputFormat::basic`/`detailed` is requested.
- **Strict warnings on core target**: Add `option(OASCPP_ENABLE_WARNINGS "Enable strict compiler warnings" ON)` in [CMakeLists.txt](file:///Users/merlot/codes/oascpp/CMakeLists.txt) and apply `-Wall -Wextra -Wpedantic` (GCC/Clang) or `/W4` (MSVC) to `oascpp` as well as test targets.

---

### 3.4 Official JSON Schema 2020-12 Test Suite Integration & Verification

#### CMake Configuration
- Add to root [CMakeLists.txt](file:///Users/merlot/codes/oascpp/CMakeLists.txt):
  - `option(OASCPP_BUILD_CONFORMANCE_TESTS "Build the official JSON Schema 2020-12 conformance test runner" OFF)`
  - `set(OASCPP_CONFORMANCE_SUITE_DIR "" CACHE PATH "Optional local path to JSON-Schema-Test-Suite")`
- When enabled:
  - Requires `nlohmann_json` (`find_package(nlohmann_json REQUIRED)`).
  - If `OASCPP_CONFORMANCE_SUITE_DIR` is empty, fetches a pinned commit/tag of `https://github.com/json-schema-org/JSON-Schema-Test-Suite.git` via `FetchContent`.
  - Builds `oascpp_conformance_tests` (GoogleTest + CTest) in `tests/`.

#### Test Runner Architecture
- Pre-loads all JSON files under `<suite>/remotes/` into a shared `SchemaRegistry` mapped to `http://localhost:1234/<relative-path>`.
- Pre-loads the official Draft 2020-12 meta-schema files (when referenced by `vocabulary.json` or `$schema` tests) into `SchemaRegistry`.
- Configures `ValidationOptions` with `make_std_regex_matcher()`. For `optional/format/*.json`, enables `format_assertion = true` and `make_default_format_checker()`.
- Registers every test group/case with a readable GTest name (`<file>/<group>/<test>`) so individual cases can be filtered via `--gtest_filter`.

#### Acceptance Criteria
1. **Unit tests (`oascpp_tests`)**: All existing tests pass plus new unit tests covering URI resolution, `$id` embedded resources, `SchemaRegistry`/`DocumentLoader`, `$dynamicRef` dynamic scope, transactional annotations, `unevaluatedProperties`/`unevaluatedItems`, `OutputFormat::flag/basic/detailed`, `$vocabulary`, `multipleOf` precision, `std_regex.hpp`, and `formats.hpp`.
2. **Official Required Suite (`tests/draft2020-12/*.json`)**: **100% pass rate, zero skipped tests.**
3. **Official Optional Suite (`tests/draft2020-12/optional/*.json`)**: Explicitly partitioned into:
   - Enforced optional suites (e.g., `format-assertion`, `non-bmp-regex` where supported, `float-overflow`, standard `optional/format/*`).
   - Explicitly documented `GTEST_SKIP` allowlist for out-of-scope platform/arithmetic constraints (e.g., arbitrary-precision `bignum`, IDN/IRI Unicode domain formats, `ecmascript-regex` features unsupported by `std::regex`), ensuring no silent skips.
4. **Zero compiler warnings** across `oascpp`, `oascpp_tests`, and `oascpp_conformance_tests` under `-Wall -Wextra -Wpedantic`.

---

## 4. File Layout Plan

### New Public Headers
- `include/oascpp/schema/registry.hpp` — `SchemaRegistry`, `DocumentLoader`
- `include/oascpp/schema/output.hpp` — `OutputFormat`, `Annotation`, `AnnotationValue`, `OutputNode`
- `include/oascpp/schema/std_regex.hpp` — opt-in `<regex>` `PatternMatcher`
- `include/oascpp/schema/formats.hpp` — opt-in pure C++17 `FormatChecker`

### New Internal Files
- `src/schema/detail/uri.hpp`, `src/schema/detail/uri.cpp` — RFC 3986 URI parser & resolver
- `src/schema/detail/compiler_resources.cpp` — `$id` resource discovery, `$anchor`/`$dynamicAnchor`, `$vocabulary`
- `src/schema/detail/validator_unevaluated.cpp` — `unevaluatedProperties`, `unevaluatedItems`, annotation queries
- `src/schema/detail/validator_output.cpp` — `basic` / `detailed` Standard Output Format builder
- `src/schema/registry.cpp` — `SchemaRegistry` implementation

### New Tests
- `tests/test_uri.cpp` — RFC 3986 URI resolution unit tests
- `tests/test_schema_2020_12.cpp` — `$id`, `SchemaRegistry`, `DocumentLoader`, `$dynamicRef`, annotations, `unevaluated*`, `OutputFormat`, `$vocabulary`
- `tests/test_formats_regex.cpp` — opt-in `std_regex.hpp` and `formats.hpp` tests
- `tests/conformance_runner.cpp` — official JSON Schema 2020-12 Test Suite runner
