# Schema Subsystem Foundations for API Backends — Design Spec

**Date:** 2026-12-11  
**Status:** Ready for Review  
**Phase:** Phase 0 of the API roadmap (next phase of work)  
**Target Version:** `oascpp` 0.4.0  
**Supersedes:** `docs/architecture/multi-specification-api-architecture-design.md` (deprecated)  
**Builds on:** `docs/superpowers/specs/2026-12-10-json-schema-2020-12-conformance-design.md` (implemented)

---

## 1. Purpose

This spec **constrains the next phase of work**. It defines:

1. The exact scope of Phase 0: schema-subsystem capabilities that every future
   API backend (OpenAPI 3.1 / 3.2 / 3.0, Swagger 2.0) depends on.
2. Hard rules that Phase 0 implementation must follow.
3. Architectural decisions that are **locked** for all subsequent phases, so later
   specs cannot reintroduce the defects found in the deprecated architecture
   document.

Phase 0 adds **no OpenAPI, routing, HTTP, or codec feature**. It makes the
schema engine usable as an embedded subsystem of a document compiler.

### 1.1 Why this phase comes first

The current engine (verified against `include/oascpp/schema/*.hpp` at commit
`e74aded`) has these structural limits:

| # | Current behavior | Why it blocks API backends |
| --- | --- | --- |
| L1 | `SchemaCompiler::compile(document, root, options)` compiles one root; `CompiledSchema` has one `root_`. | An API document has hundreds to thousands of schema entry points that must share one graph, one `$ref` memo table and one resource index. |
| L2 | `Validator` only validates from `CompiledSchema::root()`. | Runtime must validate a parameter or body against an arbitrary `SchemaId`. |
| L3 | `profile_` and `vocabularies_` are single fields on `CompiledSchema`; `resolve_dialect()` reads only the root `$schema`. | OpenAPI 3.1 has `jsonSchemaDialect` plus per-Schema-Object `$schema`; external references may introduce other dialects. Dialect is a per-resource property. |
| L4 | `discover_resources()` starts at the document root and assumes the root is a schema. | In an OpenAPI document the root is not a schema; `$id` / `$anchor` / `$dynamicAnchor` inside `components/schemas` are never indexed. |
| L5 | `CompileOptions::max_schemas = 4096`. | Large real-world API descriptions exceed this. |
| L6 | No way to ask "what instance types can `SchemaId` accept?". | Query, path, header and cookie values arrive as strings; coercing them requires schema-driven type hints. |
| L7 | Unknown vocabularies are either rejected (required) or ignored; their keywords are dropped. | OpenAPI Schema Object keywords (`discriminator`, `xml`, `externalDocs`, `example`) must be preserved without adding OpenAPI fields to `SchemaNode`. |
| L8 | `readOnly` / `writeOnly` are only visible as annotations in `basic` / `detailed` output. | Request and response validation must enforce them cheaply and directionally. |

---

## 2. Scope

### 2.1 In scope (deliverables D1–D8)

| ID | Deliverable | Resolves |
| --- | --- | --- |
| D1 | Multi-entry compile session | L1 |
| D2 | Validation from any `SchemaId` | L2 |
| D3 | Per-resource dialect and vocabularies | L3 |
| D4 | Subtree-scoped, lazy resource discovery in non-schema documents | L4 |
| D5 | Configurable compile limits with realistic defaults | L5 |
| D6 | Schema type introspection API | L6 |
| D7 | Annotation-only extension vocabularies (built-in OAS 3.1 base vocabulary) | L7 |
| D8 | Direction-aware `readOnly` / `writeOnly` enforcement | L8 |

### 2.2 Out of scope (explicitly deferred)

- Generic `DocumentStore` / `ResourceResolver` extraction (Phase 1, driven by the
  OpenAPI compiler as its first real consumer).
- Any OpenAPI or Swagger document model, routing, parameter decoding/coercion,
  media codecs, security evaluation.
- Schema dialects other than 2020-12 and OpenAPI 3.1 (`openapi30`, `draft4`,
  `draft7`, `2019-09`, Swagger 2.0 schema).
- Assertion-capable (validating) extension keywords.
- YAML adapter and line/column source positions.
- OpenAPI 3.0 `required` + `readOnly` relaxation semantics.

---

## 3. Hard Rules for Phase 0

1. **Backward compatibility.** Every public signature in
   `include/oascpp/schema/*.hpp` that exists at commit `e74aded` keeps compiling
   with identical behavior. New capability is additive. Deprecations are
   documented in comments, not removed.
2. **Conformance.** `oascpp_conformance_tests` keeps a 100% pass rate on required
   `draft2020-12` tests with an unchanged skip allowlist. `oascpp_tests` stays
   green after every commit.
3. **No OpenAPI concepts in the schema namespace** beyond the OAS 3.1 base
   vocabulary URI and its keyword names in D7. `SchemaNode` gains no fields for
   paths, operations, parameters, responses, or security.
4. **Core stays dependency-free.** No `<regex>`, `<iostream>`, `<sstream>`, or
   third-party headers in core headers or `liboascpp.a` sources.
5. **Immutability.** `CompiledSchema` is immutable after `finish()`. All mutable
   validation state lives in the per-call `ValidationRun`.
6. **Hot path.** The single-entry `flag`-mode path must not gain heap
   allocations per `check()` call. D8 and D6 cost nothing when unused.
7. **Resolution stays behind one seam.** All URI/reference resolution introduced
   or touched in this phase is routed through `SchemaCompiler`'s existing
   resolution functions (`resolve_reference`, `resolve_dynamic_reference`,
   `load_document`, `discover_resources`), so Phase 1 can extract it without
   chasing scattered call sites.
8. **TDD and small commits.** Each deliverable lands as one or more commits, each
   with tests written first, and with the build warning-free under
   `OASCPP_ENABLE_WARNINGS=ON`.

---

## 4. Detailed Design

### D1. Multi-entry compile session

New public type in `include/oascpp/schema/compiler.hpp`:

```cpp
class SchemaCompileSession {
 public:
  // The root document is borrowed and becomes doc_index 0.
  SchemaCompileSession(const ParsedDocument& root_document, CompileOptions options = CompileOptions());

  // Registers an additional caller-owned document (doc_index >= 1) under a
  // canonical URI, without compiling anything in it.
  Result<std::uint32_t> add_document(std::string_view uri, std::shared_ptr<const ParsedDocument> document);

  // Compiles the schema at `location` (if not already compiled) and returns its
  // stable SchemaId. `base_uri` is the base URI in effect at that location
  // (normally the enclosing document's URI); empty means "the document's URI".
  // Repeated calls for the same location return the same SchemaId.
  Result<SchemaId> add_entry(DocumentRef location, std::string_view base_uri = {});

  // Same as add_entry, but resolves a URI reference (e.g. "#/components/schemas/Pet"
  // or "common.json#/$defs/Id") relative to `base_uri`.
  Result<SchemaId> add_entry_by_reference(std::string_view reference, std::string_view base_uri);

  // Finalizes resources and anchors and returns the immutable graph. The
  // session is unusable afterwards.
  Result<CompiledSchema> finish() &&;
};
```

Rules:

- One session produces **one** `CompiledSchema`. All entries share the node pool,
  the `DocumentRef -> SchemaId` memo table, resource and anchor indexes, and the
  owned external documents.
- `CompiledSchema` gains:
  - `std::vector<SchemaId> entries_` and accessors `entry_count()`,
    `entry(std::size_t)`;
  - `contains(SchemaId) const noexcept`.
- `root()` keeps its current meaning: the first entry (or `no_schema`).
  `valid()` becomes "at least one entry compiled".
- `SchemaCompiler::compile(document, root, options)` is reimplemented as a session
  with exactly one entry. Its observable behavior is unchanged.
- A failed `add_entry` returns its `Error` and **poisons** the session: later
  calls and `finish()` return the first error. Partial graphs are never
  returned.
- `schema::Schema` is unchanged. No owning wrapper for multi-entry graphs is added
  in Phase 0. The caller keeps the root document alive, exactly as with
  `SchemaCompiler::compile` today. The owning wrapper belongs to the Phase 1
  `openapi::Api` type (see §6, C9).

### D2. Validation from any `SchemaId`

Additions to `include/oascpp/schema/validator.hpp`:

```cpp
class Validator {
 public:
  [[nodiscard]] ValidationResult validate(SchemaId entry, ValueView instance) const;
  [[nodiscard]] EvaluationResult evaluate(SchemaId entry, ValueView instance) const;
};

[[nodiscard]] ValidationResult validate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        ValidationOptions options = ValidationOptions());
[[nodiscard]] EvaluationResult evaluate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        ValidationOptions options = ValidationOptions());
```

Rules:

- Existing overloads delegate with `entry = schema.root()`.
- `!schema.contains(entry)` produces `ErrorCode::schema_invalid` with the message
  `"entry schema is not part of this compiled graph"`. It never throws.
- The dynamic scope starts with the entry node's resource. Error and annotation
  `keyword_location` values are relative to the entry. `absolute_keyword_location`
  remains the canonical resource URI plus pointer.
- A `Validator` instance can be shared across threads. Calls on the same
  `Validator` with different entries are independent.

### D3. Per-resource dialect and vocabularies

`SchemaResource` gains:

```cpp
Dialect dialect = Dialect::draft2020_12;   // never auto_detect after compilation
std::uint16_t vocabularies = 0;
```

`CompileOptions` gains:

```cpp
// Dialect for resources that declare no `$schema`. This is the hook for
// OpenAPI 3.1 `jsonSchemaDialect`. `Dialect::auto_detect` here means
// "inherit from the enclosing resource, else draft2020_12".
Dialect default_dialect = Dialect::auto_detect;
```

Resolution rules, applied when a resource is created in D4 discovery:

1. If the resource root has a string `$schema`, resolve it. Known URIs map
   directly. Unknown URIs are resolved as custom meta-schemas through
   registry/loader and their `$vocabulary` is read. Unknown required
   vocabularies fail with `ErrorCode::unsupported_dialect` (current behavior).
2. Else inherit from the lexically enclosing schema resource, if any.
3. Else use `CompileOptions::default_dialect`. If that is `auto_detect`, use
   `CompileOptions::dialect` (preserving today's behavior for existing callers).
4. A resolved dialect whose profile has `supported == false` fails compilation
   with `ErrorCode::unsupported_dialect` and the resource URI in the message.

Engine changes:

- Keyword readers and `ValidationRun` obtain the profile and vocabulary bits
  from `schema_.resource(node.resource_id)`, not from global fields.
  Precompute a per-resource `DialectProfile` table in `CompiledSchema` so the
  lookup is an index, not a recomputation.
- `CompiledSchema::profile()` and `vocabularies()` remain, return the root
  entry's resource values, and are marked deprecated in comments.
- `$schema` is only honored at resource roots. A `$schema` on a non-resource
  subschema is ignored (2020-12 semantics).

### D4. Subtree-scoped, lazy resource discovery

Concepts:

- **Document identity.** Each document in the session has a canonical URI (the
  root document uses `CompileOptions::base_uri`, else the empty-URI sentinel used
  today). JSON Pointer fragments resolve against the **document root**,
  whether or not the root is a schema.
- **Schema resource.** Created only at schema locations that are actually
  compiled (entries and everything reachable from them), never by blind
  whole-document traversal.

Rules:

1. When `compile_schema_in(doc, view)` reaches a node that has no resource
   assignment yet, it runs `discover_resources(doc, view, base_uri)` on that
   subtree. `base_uri` is the nearest already-known resource base above the
   node, else the document URI. Discovery keeps today's keyword-aware walk
   (schema-valued keywords only; never `enum`, `const`, `default`, `examples`).
2. The document root is treated as a schema resource **only** when it is itself
   compiled as a schema (today's `Schema::compile` path). It is never treated as
   one merely because a fragment pointer starts there.
3. `$ref: "doc#/components/schemas/Pet"` into a non-schema document compiles the
   target node as a schema, because the **reference context** determines how the
   target is interpreted, not the document's content.
4. A reference whose target is a plain-name fragment (`#Pet`) or an `$id`-based
   URI that has not been discovered yet is recorded as **pending** (extending
   the existing `PendingAnchor` mechanism) instead of failing immediately.
   `finish()` resolves pending references after the subtrees of all entries are
   discovered, compiling targets as needed. This makes results independent of
   `add_entry` order. A reference still unresolved at `finish()` fails with
   `ErrorCode::unresolved_reference`, and the message must state that anchors and
   `$id`s are only searched in compiled schema subtrees.
5. Discovery output is identical to today's whenever the root document is a
   schema compiled from its root. This is required for conformance stability.

### D5. Compile limits

`CompileOptions` changes:

```cpp
std::size_t max_schemas = 1u << 20;   // was 4096
std::size_t max_documents = 1024;     // new
std::size_t max_depth = 256;          // unchanged
```

- Limits apply per session, not per entry.
- Exceeding a limit fails with `ErrorCode::schema_invalid` and a message naming
  the limit and its configured value.
- A test compiles at least 10,000 distinct entries into one session.

### D6. Schema type introspection

New header `include/oascpp/schema/inspect.hpp`. It is read-only and has no
side effects:

```cpp
struct TypeHint {
  std::uint8_t possible_types = 0;  // TypeBit mask; 0 means "unknown / any"
  bool nullable = false;            // convenience: possible_types & type_bit_null
  bool never = false;               // schema is unsatisfiable (e.g. `false`)
};

[[nodiscard]] TypeHint type_hint(const CompiledSchema& schema, SchemaId id);

// Candidate subschemas that apply to a member value / array element. Each
// SchemaId in the result applies (conjunctively) by the static rules below.
[[nodiscard]] std::vector<SchemaId> property_schemas(const CompiledSchema& schema, SchemaId id,
                                                     std::string_view name);
[[nodiscard]] std::vector<SchemaId> item_schemas(const CompiledSchema& schema, SchemaId id,
                                                 std::size_t index);
```

Static rules. The result is a **sound over-approximation**: it may admit more
types than validation would accept, but it never excludes a type that some
valid instance could have.

| Construct | `type_hint` rule |
| --- | --- |
| `type` present | mask from `node.types` (`integer` implies a subset of `number`) |
| boolean `false` schema | `never = true` |
| `$ref` | intersect with the target's hint |
| `$dynamicRef` | use the static fallback target (dynamic scope is a runtime concept) |
| `allOf` | intersect all branches |
| `anyOf` / `oneOf` | union of branches, then intersect with the node's own `type` |
| `if`/`then`/`else` | union of `then` and `else` (the absent branch counts as "any"), intersected with the node |
| `enum` / `const` | mask of the literal values' kinds |
| `not` | ignored (no narrowing) |
| cycles | a revisited `SchemaId` contributes "any" (terminates) |

`property_schemas` collects, through `$ref`/`allOf` (and the union of
`anyOf`/`oneOf` branches), the matching `properties` entry, every
`patternProperties` entry (only when the caller-supplied matcher is
unavailable: include all, conservatively), and otherwise `additionalProperties`.
`item_schemas` uses `prefixItems[index]`, else `items`. These functions are
consumed by Phase 2 parameter coercion; Phase 0 ships them with unit tests only.

### D7. Annotation-only extension vocabularies

`CompileOptions` gains:

```cpp
struct ExtensionVocabulary {
  std::string uri;
  std::vector<std::string> keywords;  // captured verbatim as annotations
};
std::vector<ExtensionVocabulary> extension_vocabularies;
```

Rules:

- A built-in extension vocabulary is always registered:
  `https://spec.openapis.org/oas/3.1/vocab/base` with keywords
  `discriminator`, `xml`, `externalDocs`, `example`.
- An extension vocabulary is **active** for a resource when its dialect is
  `openapi31`, or when the resource's meta-schema `$vocabulary` lists it (as
  `true` or `false`).
- Keywords of active extension vocabularies are stored as `AnnotationEntry`
  (zero-copy `DocumentRef`) in the existing `annotation_pool_`, and are emitted in
  `basic` / `detailed` output like `title` or `default`.
- A meta-schema that lists a registered extension vocabulary as `true` no longer
  fails with `unsupported_dialect`. Unknown, unregistered required vocabularies
  still fail.
- New accessor for later phases (e.g. `discriminator`-accelerated `oneOf`):
  `[[nodiscard]] ValueView keyword_value(SchemaId id, std::string_view keyword) const;`
  on `CompiledSchema`. It returns an invalid view when the keyword is absent.
- Extension keywords never change validation outcome in Phase 0.

### D8. Direction-aware `readOnly` / `writeOnly`

`ValidationOptions` gains:

```cpp
enum class AccessMode : std::uint8_t { none = 0, request = 1, response = 2 };
AccessMode access_mode = AccessMode::none;
```

`ErrorCode` gains (appended at the end of the schema keyword group, before the
runtime group, with `to_string` updated):

```cpp
object_read_only_property,   // "object_read_only_property"
object_write_only_property,  // "object_write_only_property"
```

Rules:

- `none`: today's behavior, zero cost.
- `request`: an object member whose **successfully evaluated** subschemas
  include `readOnly: true` produces `object_read_only_property` at that member's
  instance path.
- `response`: same for `writeOnly: true` with `object_write_only_property`.
- Evaluation uses the existing transactional annotation log, restricted to
  `readOnly` / `writeOnly`. When `access_mode != none`, the compiler-recorded
  metadata for these two keywords is collected even in `flag` output. Failed
  branches are rolled back, so a `readOnly` inside a failed `anyOf` branch
  never triggers.
- `CompiledSchema` records `has_access_keywords_`. If the graph has no
  `readOnly`/`writeOnly`, D8 is a no-op even when enabled.
- `required` is **not** relaxed by access mode in Phase 0 (OpenAPI 3.0 semantics
  belong to the 3.0 dialect phase).

---

## 5. Testing and Acceptance

### 5.1 New test files

- `tests/test_schema_session.cpp`: D1, D2, D5 (multi-entry sharing of `$ref`
  memo, poisoning, 10,000-entry session, `validate(SchemaId, …)`,
  foreign/invalid `SchemaId`, concurrent validation of different entries from
  multiple threads on one `Validator`).
- `tests/test_schema_resources.cpp`: D3, D4 (non-schema root document with
  `components/schemas`, `$id` and `$anchor` inside it, cross-document refs into
  non-schema documents, `default_dialect` inheritance, per-resource `$schema`
  mixing `draft2020_12` and `openapi31`, unsupported dialect inside a sub-resource
  failing with its URI).
- `tests/test_schema_inspect.cpp`: D6 (every row of the rule table, cycles,
  `false` schema, `$dynamicRef` fallback).
- `tests/test_schema_extensions.cpp`: D7, D8 (OAS base keywords captured and
  emitted, registered required vocabulary accepted, unknown required vocabulary
  rejected, request/response access modes, rollback inside failed branches,
  zero-cost when disabled).

### 5.2 Acceptance criteria

1. All existing `oascpp_tests` pass without modification of existing
   assertions.
2. `oascpp_conformance_tests` (required `draft2020-12`) pass at 100% with the
   unchanged skip allowlist.
3. All new tests in §5.1 pass.
4. Zero warnings with `OASCPP_ENABLE_WARNINGS=ON` on GCC/Clang.
5. An ASan + UBSan build (`-fsanitize=address,undefined`) of `oascpp_tests` and
   `oascpp_conformance_tests` passes. Add a CMake option
   `OASCPP_ENABLE_SANITIZERS` (default `OFF`).
6. Conformance-runner wall time does not regress by more than 10% versus
   commit `e74aded` on the same machine (recorded in the PR description).
7. `README.md` documents `SchemaCompileSession`, `validate(SchemaId, …)`,
   `default_dialect`, `inspect.hpp`, extension vocabularies, and `AccessMode`.
8. `OASCPP_VERSION_*` and the CMake project version are bumped to `0.4.0`.

---

## 6. Locked Decisions for Subsequent Phases

Every future spec (Phase 1+) **must** conform to these decisions or explicitly
supersede this section with justification.

| ID | Decision |
| --- | --- |
| C1 | **Phase order:** Phase 1 = OpenAPI 3.1 document compiler, together with the generic `DocumentStore`/resolver extraction driven by it. Phase 2 = routing and parameter decoding/coercion (using D6). Phase 3 = request/response exchanges and codecs. Phase 4 = security, callbacks, webhooks, links. **Before** any OpenAPI 3.0 or Swagger 2.0 document backend, its schema dialect (`openapi30`, Swagger 2.0 schema) ships with its own conformance tests. |
| C2 | **Version matrix:** OpenAPI 3.1 and **3.2** are first-class targets; 3.0 and Swagger 2.0 follow. Each version is tested independently and is never an alias of another. |
| C3 | **Open enumerations:** `HttpMethod` supports arbitrary method tokens (OAS 3.2 `additionalOperations`, `QUERY`). `ParameterLocation` includes `querystring`. Media types support sequential/streaming item schemas (OAS 3.2 `itemSchema`). The base-URI logic supports OAS 3.2 `$self`. |
| C4 | **Interpretation by context:** content-based profile detection applies only to entry documents. A referenced document is interpreted by the reference context (Schema Object, Parameter, Response, ...). |
| C5 | **Dialect granularity:** schema dialect is per schema resource (D3). API profiles supply only a default (`jsonSchemaDialect`). |
| C6 | **Handles, not strings:** compiled API structures and diagnostics reference sources by `DocumentRef`-style integer handles. URIs and JSON Pointers are materialized only when needed. |
| C7 | **Caller-constructible inputs:** runtime inputs (HTTP views, security evidence) use caller-constructible views (a project-provided C++17 span type plus `std::string_view`), never compiled-pool types such as `SchemaRun`. |
| C8 | **Diagnostics partitioning:** OpenAPI/HTTP diagnostics do not embed a full `ValidationResult` per item and do not grow the core `ErrorCode` enum without a category scheme. The Phase 1 spec must define `ErrorCode` categories (ranges or a `category()` function) before adding API codes. |
| C9 | **Ownership:** each top-level compiled artifact has an owning wrapper (as `schema::Schema` does today), e.g. `openapi::Api` holding documents, the shared `CompiledSchema` (from one `SchemaCompileSession`), and the compiled API IR. |
| C10 | **Structural validation by dogfooding:** OpenAPI document structure is validated by compiling the official OAI-published JSON Schemas for each version with the oascpp schema engine. Semantic rules (uniqueness, path-parameter coverage, reference kinds) are implemented in code. |
| C11 | **No speculative backends:** no AsyncAPI or other non-HTTP kind appears in enums or IR until a spec for it exists. |
| C12 | **Parameter coercion** is schema-driven through `inspect.hpp` (D6). It never guesses types from string content alone. |
| C13 | **Swagger 2.0 lowering** must define an explicit mapping for `collectionFormat` (including the unmapped `tsv`), `formData`/`type: file`, `allowEmptyValue`, and document-level `consumes`/`produces`, or carry source-specific fields in the IR. |
| C14 | **Routing** supports partial-segment templates (`/files/{name}.{ext}`), rejects equivalent templates that differ only in variable names, defines percent-decoding order relative to matching, and honors path/operation-level `servers` overrides. |
| C15 | **Every phase** keeps the §3 rules 1–6 (compatibility, conformance, dependency-free core, immutability, hot path) and adds performance acceptance criteria (compile time on a large description, per-request allocations), plus fuzz targets for any new parser or decoder. |

---

## 7. Risks

- **D4 anchor visibility:** plain-name anchors outside compiled subtrees are not
  found. This is intentional (no whole-document schema guessing). The mitigation
  is the explicit error message, and Phase 1 registering all Schema Object
  locations as entries.
- **D3 profile lookup cost:** per-node resource indirection must stay an array
  index. Benchmark through acceptance criterion 6.
- **D6 over-approximation:** hints are deliberately loose. Phase 2 must still
  validate coerced values against the full schema.
- **D8 semantics:** OpenAPI 3.1 states that sending `readOnly` properties in a
  request is discouraged ("SHOULD NOT"), not forbidden. Enforcement is opt-in
  through `AccessMode` for that reason.
