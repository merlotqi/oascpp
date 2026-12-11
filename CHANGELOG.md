# Changelog

All notable changes to `oascpp` are documented here. The project is pre-alpha, so
version headings mark development milestones rather than tagged releases.

## [0.4.0] - 2026-12-11

Phase 0 of the OpenAPI backend: the compiled graph becomes an API that a backend
can drive — multiple entry points, per-resource dialects and vocabularies, static
type introspection, direction-aware access keywords — plus an end-to-end Petstore
example.

### Added

- **Incremental compilation (`SchemaCompileSession`)** — a
  `SchemaCompileSession(const ParsedDocument&, CompileOptions)` registers extra
  documents by URI with
  `add_document(std::string_view uri, std::shared_ptr<const ParsedDocument>)` and
  schema entry points with `add_entry(DocumentRef, base_uri)` or
  `add_entry_by_reference(reference, base_uri)`. Every entry shares one memoised
  graph, so a `$ref` that targets an already-registered entry reuses that exact
  node; registering the same location twice returns the same `SchemaId`, and
  `finish() &&` returns the `CompiledSchema`. The session is move-only.

- **Validation and evaluation from any entry point** —
  `Validator::validate(SchemaId, ValueView)` and
  `Validator::evaluate(SchemaId, ValueView)`, with matching free functions, start
  a run at the chosen entry. A handle that is not part of the graph fails with
  `ErrorCode::schema_invalid` and the message
  `entry schema is not part of this compiled graph` instead of mis-dispatching.

- **Per-resource dialect and vocabulary sets** — each `SchemaResource` now
  carries `dialect` and `vocabularies`. A resource uses a known `$schema` from
  its root, or a custom meta-schema whose `$vocabulary` the registry or loader
  can read; otherwise it inherits from the lexically enclosing resource, and a
  resource without either uses `CompileOptions::default_dialect` (whose
  `auto_detect` falls back to `CompileOptions::dialect`).
  `CompiledSchema::resource_profile()` and `resource_vocabularies()` expose the
  result, and keyword readers and the validator consult the node's own resource.
  `CompiledSchema::profile()` is deprecated in favour of the per-resource
  accessors.

- **Subtree-scoped resource discovery and deferred references** — `$id`,
  `$anchor` and `$dynamicAnchor` are discovered per compiled subtree and
  assigned idempotently; a `$ref` whose target has not been registered yet is
  queued as a `PendingRef` and drained at `finish()`, so the order in which
  entries and documents are added no longer matters. `register_document` lets
  pointer-only fragments start from a document root that is not a schema
  resource.

- **Annotation-only extension vocabularies** — `ExtensionVocabulary{uri,
  keywords}` and `CompileOptions::extension_vocabularies` capture listed
  keywords verbatim as annotations that never change the validation outcome, and
  `CompiledSchema::keyword_value(schema, keyword)` reads them back. The OpenAPI
  3.1 base vocabulary — `discriminator`, `xml`, `externalDocs`, `example` — is
  built in and active for every `openapi31` resource. A meta-schema that requires
  an unregistered vocabulary fails compilation with `unsupported_dialect`.

- **Static type introspection (`oascpp/schema/inspect.hpp`)** —
  `type_hint(graph, id)` returns a `TypeHint` (`possible_types` is a `TypeBit`
  mask where 0 means any, plus `nullable` and `never`), and
  `property_schemas(graph, id, name)` / `item_schemas(graph, id, index)` resolve
  member schemas without running a validation pass. The analysis is a sound
  over-approximation: `integer` is folded into `number`, unsatisfiable
  intersections become `never`, cycles terminate, and an empty branch is treated
  as any.

- **Direction-aware access keywords** — `AccessMode{none, request, response}`
  and `ValidationOptions::access_mode`. In `request` mode a `readOnly` object
  property fails with `object_read_only_property`; in `response` mode a
  `writeOnly` property fails with `object_write_only_property`. Access
  annotations roll back with a failed composition branch, so a non-read-only
  `anyOf` branch can still match. `none` (the default) keeps both keywords as
  plain annotations.

- **Examples module** — `examples/` compiles an OpenAPI 3.1 Petstore document,
  registers `examples/schemas/location.json` as a second document, and runs 15
  validation cases plus 5 introspection checks over `components.schemas`,
  covering compositions with `unevaluatedProperties`, external `$ref`,
  `readOnly`/`writeOnly`, discriminators and nullable unions.
  `OASCPP_BUILD_EXAMPLES` (default `ON`) adds the `oascpp_examples` CTest.

- **JSON formatting configuration** — `.prettierrc.json` (2-space indent, width
  100, LF line endings, preserved object wrapping) and `.prettierignore`; the
  example JSON is checked with `npx prettier@3 --check "**/*.json"`.

### Changed

- **Compile limits** — `CompileOptions::max_schemas` now defaults to 1,048,576
  and `max_depth` to 256; the new `max_documents` (1024) bounds how many
  documents one graph may register.
- **Package version** — 0.4.0. The README documents the schema foundations, the
  examples module and the sanitizer build.

### Build

- New `OASCPP_ENABLE_SANITIZERS` option builds the library and its consumers
  with AddressSanitizer and UndefinedBehaviorSanitizer (MSVC: AddressSanitizer
  only). On MSVC every static library in the test build, GoogleTest included,
  must be instrumented with the same flag.
- New `OASCPP_BUILD_EXAMPLES` option (default `ON`); the examples target links
  `nlohmann_json::nlohmann_json`, fetching nlohmann/json v3.11.3 when no package
  is found.
- `target_link_options(oascpp PUBLIC /fsanitize=address)` is emitted alongside
  the compile flag on MSVC, so consumers of the static library link correctly.

### Tests

- New suites `OascppSchemaSession`, `OascppSchemaResources`,
  `OascppSchemaInspect` and `OascppSchemaExtensions` cover entry-point
  validation, per-resource dialect resolution, introspection, extension
  vocabularies and access modes. The official `draft2020-12` conformance suite
  and the example runner remain green under `ctest` (3/3 targets).

## [0.3.0] - 2026-12-10

The JSON Schema 2020-12 engine becomes complete: multi-document compilation, the
full keyword set including dynamic references and `unevaluated*`, and the
official validation suite passing in full.

### Added

- **Dialect-driven compiler and validator** — one interpreter is driven by
  `DialectProfile` data rather than a second compiler. The `draft2020-12` and
  OpenAPI 3.1 profiles are supported; other dialects report
  `ErrorCode::unsupported_dialect` instead of silently mis-validating.
- **RFC 3986 URI support** — parser, resolver and percent-decoder for `$id`
  bases and `$ref` targets.
- **Multi-document compiled graphs** — `CompiledSchema` holds documents,
  resources and compiled nodes; `SchemaRegistry` embeds known schemas and
  `DocumentLoader` is the synchronous seam for external documents. `$ref`
  resolves at compile time, cycles are legal, and an unresolved reference is a
  compile error.
- **Identifiers, anchors and dynamic references** — `$id` resource discovery,
  `$anchor`, `$dynamicAnchor`, and runtime `$dynamicRef` dispatch through the
  dynamic scope (outermost resource first) with a static fallback.
- **Transactional annotation engine** — annotations are appended to a flat log
  that rolls back with a failed branch. `EvaluationResult` exposes the log and
  the Standard Output Format through `OutputFormat::flag` (fastest), `basic`
  (flat list) and `detailed` (tree).
- **`unevaluatedProperties` and `unevaluatedItems`** — enforced through that
  log. `anyOf` evaluates every branch so later branches can still annotate
  properties.
- **Vocabulary-aware compilation** — `$vocabulary` on a custom meta-schema
  selects the active keyword families; an unknown required vocabulary fails
  compilation. `format` stays an annotation unless
  `ValidationOptions::format_assertion` or a format-assertion vocabulary turns
  it into an assertion.
- **Optional regex and format modules** — `oascpp/schema/std_regex.hpp` and
  `oascpp/schema/formats.hpp` provide `PatternMatcher` and `FormatChecker`
  implementations; the core stays free of `<regex>`.
- **C++ type binding** — `oascpp/binding.hpp` maps validated documents onto user
  types through field registration, decoding vectors and optionals and reporting
  JSON Pointer diagnostics.
- **Official conformance runner** — the `draft2020-12` suite is wired in through
  FetchContent as an optional target (off by default, pinned revision) with an
  explicit, documented skip list for out-of-scope optional cases.

### Changed

- **Error paths** — `ErrorPath` is materialized lazily, so paths are stored only
  when a diagnostic survives.
- **Tests** — the hand-rolled harness was replaced by GoogleTest;
  `tests/json_dsl.hpp` builds documents directly in C++.

### Fixed

- **`multipleOf` overflow** — exact integer arithmetic is used when both values
  are integers, with a `fmod` fallback only when the floating-point quotient
  would overflow.

## [0.1.0] - 2026-11-25

Initial skeleton of the library: a dependency-free JSON value model and the
diagnostic types the later schema engine builds on.

### Added

- **Project skeleton** — CMake build exporting the `oascpp::oascpp` target,
  install rules, package config and `oascpp/version.hpp`.
- **Arena value model** — `ParsedDocument` and `ValueView` with `deep_equal`,
  plus `DocumentBuilder` for parser-free construction.
- **JSON Pointer** — RFC 6901 escaping and unescaping helpers.
- **Diagnostics** — `ErrorCode`, `ErrorPath`, `ValidationError`,
  `ValidationResult`, and `Result<T>` for cold, single-error entry points.
- **nlohmann/json adapter** — `oascpp/adapters/nlohmann_json.hpp`, which compiles
  to nothing when the dependency is absent.
