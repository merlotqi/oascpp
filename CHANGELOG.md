# Changelog

All notable changes to `oascpp` are documented here. Starting with `1.0.0`,
releases follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [1.0.0] - 2026-12-17

First stable release of `oascpp` under the MIT license: a zero-dependency C++17
OpenAPI 3.0 / 3.1 / 3.2 → JSON Schema 2020-12 → C++ struct decoding pipeline
with a built-in linear-time ECMA-262 regex engine, domain-specific
`std::error_code` diagnostics, thread-safe lock-free request execution, and
optional adapters/extensions.

### Added

- **Standalone regex module (`oascpp/regex/`)** — a dependency-free engine layer
  separate from JSON Schema:
  - [`oascpp/regex/match.hpp`](include/oascpp/regex/match.hpp) — engine-independent
    `MatchResult { matched, not_matched, unavailable }`, `Matcher`, and `Evaluator`.
  - [`oascpp/regex/ecma_262.hpp`](include/oascpp/regex/ecma_262.hpp) — linear-time
    NFA engine for the ECMA-262 subset used by JSON Schema patterns: code-point
    semantics (not byte semantics), character classes and shorthands, anchors and
    word boundaries, alternation, groups, greedy/lazy quantifiers, and Unicode
    general-category escapes generated from Unicode 16.0.0. Immutable compiled
    tables are shareable across threads and allocation-free on resident matches.
  - [`oascpp/regex/std.hpp`](include/oascpp/regex/std.hpp) — opt-in `std::regex`
    engine for differential testing and fallback; its `make_std_matcher()`
    helpers are deprecated (the header itself is marked deprecated).
  - Compiler budgets bound pattern size, syntax-tree nodes, nesting depth, class
    ranges, compile steps, and emitted instructions so a hostile schema cannot
    exhaust memory or compile time.
- **Schema pattern adapter (`oascpp/schema/pattern.hpp`)** — maps the regex module
  onto validation: `is_valid_ecma_262_regex()`, `CompiledEcma262RegexTable`,
  `make_ecma_262_regex_matcher()/evaluator()`, and
  `make_ecma_262_validation_options()`. `validator.hpp` aliases
  `PatternMatcher` / `PatternMatchResult` / `PatternEvaluator` to the engine-level
  `regex::Matcher` / `regex::MatchResult` / `regex::Evaluator`.
  `unavailable` marks validation `incomplete` rather than emitting a false
  `string_pattern` error, and patternProperties that cannot be evaluated no longer
  trigger false `additionalProperties` / `unevaluatedProperties` errors.
  `pattern_evaluator` takes precedence over a legacy `pattern_matcher` when both
  are set.
- **Regex benchmark executable (`benchmarks/bench_regex.cpp`,
  `oascpp_regex_benchmarks`)** — separate suite covering compile cost, direct
  matching, whole-schema validation, 1/2/4/8-thread validation, Unicode property
  classes, and pathological patterns, with allocation counters on single-thread
  rows.
- **Quickstart examples (`examples/quickstart`, `examples/quickstart_schema_only`)** —
  minimal end-to-end examples for the two supported entry paths: resolve a
  request `Target` from an OpenAPI operation, or resolve a component schema
  directly with `Document::schema_target()` when a document has no `paths`.
  Both use static bindings and valid/invalid JSON fixtures.
- **Runtime-binding example (`examples/runtime_bindings`)** — registers one C++
  `Order` struct twice, once with camelCase names for the `Order` schema and once
  with snake_case names for `LegacyOrder`, then decodes both wire formats into
  the same type and asserts the results are equal. It also demonstrates
  `Bindings::verify<T>()` rejecting a registry whose nested `Address` type was
  never registered, and a case that passes schema validation but fails in
  `bind_enum()`, which is the only failure layer a static binding cannot model.
- **Built-in filesystem and chrono bindings** — runtime `Bindings` and static
  `BindingTraits` decoders now support `std::filesystem::path` from UTF-8 JSON
  strings, `std::chrono::duration` from numeric counts in the duration's native
  period, and `std::chrono::system_clock::time_point` from RFC 3339 date-time
  strings. Path decoding is lexical and performs no filesystem I/O, while time
  points normalize offsets and leap seconds to the system clock epoch.
- **Value codec layer (`oascpp/binding/codec.hpp`, `detail/decode_core.hpp`)** —
  runtime `Bindings` and static `BindingTraits` now share one decoder core
  (value conversion, optional handling, schema/default propagation, containers,
  and codecs). Small stack values get declarative decoders through
  `BindingValueCodec<T>` specialisations or runtime `bind_inline_codec<T>()`,
  `bind_fixed_array<T>()`, and `bind_fixed_matrix<T>()` (row-major,
  column-major, or nested rows), backed by `decode_fixed_array()` /
  `decode_fixed_matrix()` and a structural guard (`max_inline_binding_size`,
  default-constructible, trivially destructible) that rejects heap-backed types.
- **Opt-in Eigen, GLM, and colorcpp codecs (`oascpp/binding/ext/`)** —
  `ext/eigen.hpp` (fixed-size `Matrix`/`Array`), `ext/glm.hpp` (`vec`/`mat`),
  and `ext/colorcpp.hpp` (CSS Color 4 strings or channel arrays) compile to
  nothing when their dependency is absent. Include `<oascpp/binding/ext.hpp>` or
  an individual header explicitly; `OASCPP_HAS_EIGEN`, `OASCPP_HAS_GLM`, and
  `OASCPP_HAS_COLORCPP` can be predefined to 0 or 1 to override detection.
- **New examples and tests** — `examples/custom_bindings`,
  `examples/request_linear_algebra` (Eigen), and `examples/colorcpp_theme`;
  `tests/test_binding_codec.cpp` (including allocation-counting checks),
  `tests/test_binding_eigen.cpp`, `tests/test_binding_glm.cpp`, and
  `tests/test_binding_colorcpp.cpp`.
- **Concurrency example, tests, and thread-scaling benchmarks** —
  `examples/concurrent_requests` runs a worker pool against one shared
  `Document`, `Target`, and `const Bindings` registry and checks both decode
  paths against a single-threaded reference; `tests/test_concurrency.cpp`
  covers shared compiled schemas and validation options, shared `Bindings` /
  static decode with schema defaults, shared OpenAPI targets, a shared
  compiled regex table, and a high-concurrency mixed workload;
  `benchmarks/bench_concurrent.cpp` registers `BM_Concurrent*` rows for 1, 2,
  4, and 8 threads covering validation, static and runtime decode, OpenAPI
  target decode, and compiled-regex matching.
- **Phase 1 ergonomic API** — `ValidationStatus` (`valid` / `invalid` /
  `incomplete`), `ValidationError::keyword` / `to_string()`,
  `ValidationResult::summary()`, `Result<T>` / `DecodeResult<T>` pointer and
  monadic accessors, `Bindings::verify<T>()`, unified `field()` /
  `variant_case()` descriptors, `make_format_validation_options()` /
  `make_strict_validation_options()`, one-step adapter loaders
  (`load_schema()`, `load_openapi()`), and reusable `openapi::Target` /
  `OperationView` handles with document-level default options.
- **Phase 2 encapsulation** — read-only `SchemaView` facade over compiled
  schemas, pimpl'd `SchemaCompileSession`, `CompiledSchema` shared ownership of
  source documents, private `ValidationResult` mutators behind
  `detail::ValidationResultAccess`, and non-throwing
  `DocumentBuilder::try_append()` / `try_append_member()`.
- **Domain-specific error model** — `std::error_code`-based errors with
  `CoreError`, `schema::SchemaError`, `openapi::OpenApiError`, `BindingError`,
  and coarse `ErrorCondition` categories. User-defined `std::error_category`
  values returned from `bind_custom()` now pass through `DecodeResult<T>` to
  `ValidationError::code` unchanged.
- **Fuzz harnesses (`fuzz/`)** — four `LLVMFuzzerTestOneInput` targets covering
  JSON Pointer escaping, schema compile-plus-validate, the OpenAPI document
  compiler, and the ECMA-262 engine, gated behind `-DOASCPP_BUILD_FUZZERS=ON`. Targets link libFuzzer when
  the toolchain has a runtime for it, and fall back to `standalone_main.cpp`
  otherwise (Apple clang accepts `-fsanitize=fuzzer` but ships no
  `libclang_rt.fuzzer_*`), so the same harnesses stay buildable and replayable
  everywhere. Seed corpora live in `fuzz/corpus/` and are excluded from the
  prettier check because some inputs are deliberately malformed.
- **CI covers fuzzing and the no-RTTI surface** — a `fuzz` job builds the
  harnesses with Clang and runs each for 45 seconds against the seed corpus,
  failing outright if the runner has no libFuzzer runtime so a green job always
  means real fuzzing happened; a `no-rtti` job builds the library with
  `-fno-rtti` and compiles the public headers under `-fno-rtti` and
  `-fno-rtti -fno-exceptions` with `-Werror`.
- **Strict JSON Pointer API** — `parse_json_pointer()` and
  `resolve_json_pointer()` provide an evaluated RFC 6901 surface with strict
  `~` escape validation and canonical array indices, while diagnostic rendering
  retains the lenient token helper.
- **Tri-state format evaluation** — `FormatEvaluator` can validate both string
  and numeric instance values. The default evaluator covers OpenAPI
  `int32`/`int64`/`float`/`double`, performs RFC 3986 syntax checks for URI
  formats, rejects unknown asserted formats, and reports IDN/IRI as unsupported.
- **Concrete OpenAPI request-path lookup** — `find_operation_by_path()` and
  `operation_by_path()` prefer exact paths and then match single-segment path
  template parameters.
- **Regex fuzzing and CI coverage** — `fuzz_regex` exercises the ECMA-262
  compiler and matcher. CI also builds both benchmark executables, runs the
  regex benchmark, and forces the nlohmann/json and yaml-cpp adapter tests to
  compile against real dependencies.

### Changed

- **Output-format claims are now explicit** — `OutputFormat::detailed` remains
  oascpp's shallow diagnostic tree and is not presented as the JSON Schema 2020-12
  Standard Output Format's hierarchical detailed representation. Verbose output
  is not currently supported.
- **Pattern validation now uses the built-in ECMA-262 engine by default** —
  `CompiledSchema` compiles and owns an immutable regex table at schema compile
  time, so `schema.validate(root)` checks `pattern` / `patternProperties` with no
  `ValidationOptions`. `make_strict_validation_options()` no longer includes
  `<regex>` and delegates to `make_ecma_262_validation_options()`; the core,
  presets, conformance runner, and benchmarks no longer pull in `std::regex`
  unless explicitly requested. This is source- and behaviour-breaking for callers
  that relied on patterns being skipped (result `incomplete`) when no matcher was
  supplied. Pass a fallback matcher to
  `make_ecma_262_validation_options(schema, fallback)` for full ECMA-262 coverage.
- **Regex engine moved out of `schema::detail` into a top-level `oascpp::regex`
  module** — `schema/detail/{regex_program,regex_compiler,regex_matcher,compiled_regex_table,unicode_properties}`
  became `regex/detail/{program,compiler,matcher,compiled_table,unicode_properties}`;
  `src/schema/detail/regex_*.cpp` moved to `src/regex/`. The old
  `oascpp/schema/ecma_262_regex.hpp` and `oascpp/schema/std_regex.hpp` headers
  were replaced by `oascpp/regex/ecma_262.hpp`, `oascpp/regex/std.hpp`, and the
  schema-facing `oascpp/schema/pattern.hpp`. `schema::PatternMatcher` and friends
  are now aliases of the engine-independent types in `oascpp/regex/match.hpp`.
  benchmark names changed from `BM_Builtin*` to `BM_Ecma262*`.
- **Conformance runner enables the regex suites** — `ecmascript-regex` and
  `non-bmp-regex` are no longer skipped; the runner validates with the built-in
  engine via `make_ecma_262_validation_options()`.
- **License is now MIT** (previously GPLv3).
- **The OpenAPI layer no longer requires RTTI** — `openapi/document.hpp` includes
  only `binding/types.hpp`, and `Target`'s runtime-`Bindings` `decode<T>()`
  overloads are declared only when the translation unit has RTTI enabled
  (`__cpp_rtti` / `_CPPRTTI`). A `-fno-rtti` build can now include
  `<oascpp/openapi/openapi.hpp>` and use the compile-time `decode<T>()` path
  instead of failing inside the binding registry.
- **Object member lookup is indexed** — `DocumentBuilder::finish()` builds a
  sorted child-id slice for objects with more than 8 members, so
  `ValueView::find()` / `contains()` are O(log n) rather than O(n) on wide
  objects, which also removes the quadratic factor from object `deep_equal`.
  Comparing two 256-member objects went from 53 µs to 17 µs in a Release build;
  objects at or below the threshold keep the linear scan, which is faster there.
  The new `Node::index_off` occupies what was tail padding, so `Node` stays 40
  bytes on LP64. Iteration order and duplicate-key resolution are unchanged.
- **Renamed `Kind`-named identifiers to `Type`** — `ValueKind` is now
  `ValueType`, `ValueView::kind()` is now `type()`, and the internal arena node
  field `kind` is now `type`. Test helpers and design-doc identifiers follow the
  same convention (`SuiteKind` → `SuiteType`, `Json::Kind` → `Json::Type`,
  `ReferenceKind` → `ReferenceType`, `ApiSpecKind` → `ApiSpecType`). This is a
  source-breaking rename for callers of the public API; JSON property names such
  as `"kind"` in example documents are unchanged.
- **OpenAPI validation/decode API is now target-centric** — the combinatorial
  `Document::validate_*` / `decode_*` overload families were replaced by
  `OperationView`, `Target`, `schema_target()`, and `Target::validate()` /
  `Target::decode<T>()`. Resolve once at startup, reuse per request.
- **Error codes are now `std::error_code`** — `Error::code`,
  `ValidationError::code`, and `ValidationResult::first_error_code()` no longer
  use the removed global `ErrorCode` enum. Branch on domain enums such as
  `schema::SchemaError::type_mismatch` or on `ErrorCondition` categories.
  This is a source-breaking change for callers that compared against `ErrorCode`.
- **Binding extension headers are opt-in** — `<oascpp/binding.hpp>` and
  `<oascpp/binding/static_binding.hpp>` no longer include
  `<oascpp/binding/ext.hpp>`; translation units that decode Eigen, GLM, or
  colorcpp types include the extension header explicitly. Self-detecting
  headers (adapters and extensions) now let callers predefine `OASCPP_HAS_*` to
  0 or 1 instead of redefining it.
- **`OASCPP_REQUIRE_ADAPTERS` is now `OASCPP_REQUIRE_OPTIONAL_DEPS`** — the
  option covers nlohmann/json, yaml-cpp, Eigen3, GLM, and colorcpp, and CI
  renamed its adapter job to `optional-dependencies`.
- **Schema `default` lookup follows composition** — `schema::default_value()`
  and `SchemaView::default_value()` now search `$ref`, `$dynamicRef`, `allOf`,
  `anyOf`, and `oneOf` branches (bounded, allocation-free) instead of only
  following `$ref` chains, so `default` inside a property's composition applies
  during decode.
- **`bind_enum()` / `OASCPP_STATIC_ENUM` reject empty or duplicate names** —
  matching the validation `bind()` and `bind_variant()` already performed.
- **Filesystem path decoding requires valid UTF-8** — malformed input reports
  `CoreError::invalid_value` before `std::filesystem::path` construction, so
  POSIX and Windows behave identically.
- **CI adds a ThreadSanitizer job** and extends the no-RTTI job to build the
  library without exceptions, run a no-exceptions smoke program, assert the
  `-fno-rtti` `#error` for `<oascpp/binding.hpp>`, and check the opt-in
  extension surface.

### Fixed

- **`-fno-exceptions` builds of the library** — `DocumentBuilder::validate_link()`
  and the regex matcher/table no longer contain unguarded `throw` / `try` /
  `catch`, so the static library compiles and links with `-fno-exceptions`;
  `append()` / `append_member()` abort on invalid links in that configuration
  while `try_append()` / `try_append_member()` keep returning errors.
- **`-fno-rtti` diagnostic for the runtime registry** — including
  `<oascpp/binding/bindings.hpp>` (or the umbrella `<oascpp/binding.hpp>`) with
  `-fno-rtti` now stops at a clear `#error` naming the RTTI-free alternative
  instead of raw `typeid requires -frtti` errors.
- **Failed `std::optional<T>` decodes no longer leave the optional engaged** —
  the inner value is decoded into a temporary and only assigned on success.
- **ECMA-262 parser edge cases** — alternations with more than two branches now
  fold into the binary `alternate` node the emitter expects; assertions (`^`, `$`,
  `\b`, `\B`) can no longer be quantified directly; named group names and brace
  quantifiers follow ECMA-262 rules; overlong UTF-8 encodings are rejected in
  both the compiler and matcher; UTF-16 surrogate-pair escapes are combined into
  one code point, and isolated surrogates are reported as unsupported; unknown
  Unicode properties are classified as invalid patterns.
- **Wide `required` lists validated in quadratic time** — schemas with more than
  64 required properties fell off the 64-bit presence mask onto one linear
  `instance.contains()` scan per name. Presence is now tracked in a bitset that
  stays on the stack for up to 256 names, so a wide object validates in linear
  time: a 128-property object dropped from 34 µs to 19 µs per call in a Release
  build, and doubling 64 → 128 properties now costs 2.2x instead of 4.0x.
- **Audit edge cases across adapters, regex, validation, OpenAPI, and decoding** —
  bounded nesting depth in `nlohmann_json` adapter and node/merge budgets in
  `yaml_cpp` (plus explicit `!!str`/`!!null`/`!!bool` tags and `<<:` merge key
  flattening); enforced `DocumentBuilder` root-node attachment and 32-bit storage
  limits; restored symmetric `deep_equal` on duplicate keys; fixed ECMA-262
  `emit_alternate` loop patches, wide quantifier validation, literal `{` after
  quantifiers, and `\p{Cc}`/`\p{Control}`; made `ValidationRun` snapshot/roll back
  `incomplete` state across speculative composition branches; emitted specific
  `SchemaError` codes for `additionalProperties`/`unevaluatedProperties`/`unevaluatedItems: false`,
  accurate `readOnly`/`dependentRequired` diagnostic paths, and `allOf`/`oneOf`
  `readOnly` exemptions; added OpenAPI `webhooks` compilation, `x-*` extensions in
  `paths`/`responses`, root `$schema` handling, intra-segment path templates,
  media-type wildcard ranges, and normalized `canonical_uri` dot-segments; added
  `DecodeContext` depth & recursive-default cycle guards, `allOf` schema overlays,
  branch-narrowed `std::variant` decoding, `std::monostate` null support,
  `OASCPP_STATIC_BIND_EMPTY`, and `Target::decode()` default-option preservation.

### Tests

- Added `oascpp_audit_edge_cases` (`tests/test_audit_edge_cases.cpp`) covering
  end-to-end OpenAPI, YAML/JSON adapter, ECMA-262 regex, tri-state validation,
  diagnostic path, and validate-to-decode edge cases.

- Added `OascppRegexEngine` (`tests/test_regex_engine.cpp`) covering compilation,
  malformed patterns, unsupported constructs, quantifiers, Unicode properties,
  code-point semantics, malformed UTF-8, resource budgets, and catastrophic
  patterns.
- Added `OascppEcma262Regex` (`tests/test_ecma_262_regex_schema.cpp`, replacing
  `test_builtin_regex_schema.cpp`) covering schema integration, tri-state
  evaluation, fallback delegation, patternProperties / unevaluatedProperties
  interaction, thread safety, and agreement with `std::regex` on a differential
  corpus.
- Added coverage for schema defaults inside property `allOf`/`anyOf`/`oneOf`
  (`tests/test_binding.cpp`, `tests/test_schema_session.cpp`), invalid UTF-8
  path rejection, empty/duplicate enum names, concurrent shared-`Bindings`
  decoding, and the opt-in extension headers.

## [0.9.0] - 2026-12-12

Validation and decoding hot-path zero-allocation optimizations, compile-time
sorted `properties` binary search, and a standalone micro-benchmark suite
(`oascpp_benchmarks`).

### Added

- **Stack-backed `SmallVector<T, N>` (`oascpp/detail/small_vector.hpp`)** —
  lightweight inline-buffer vector that keeps small stacks on the stack with
  zero heap allocations and falls back to heap storage when capacity exceeds `N`.
- **Micro-benchmark suite (`benchmarks/bench_validate_decode.cpp`)** —
  optional `oascpp_benchmarks` target gated behind `-DOASCPP_BUILD_BENCHMARKS=ON`
  (default `OFF`) measuring schema validation, large-object property lookup,
  runtime `Bindings` vs. compile-time `oascpp::decode<T>`, and `openapi::Document`
  validate-and-decode throughput.

### Changed

- **Zero-allocation path & scope stacks (`src/schema/detail/validation_run.hpp`,
  `oascpp/binding/detail/decode_helpers.hpp`)** — switched the validator instance
  path, dynamic-scope stack, and `DecodeContext` path to `detail::SmallVector`.
- **Zero-copy `const ValidationOptions&` (`oascpp/schema/validator.hpp`,
  `src/schema/validator.cpp`, `src/schema/detail/validation_run.hpp`)** —
  `ValidationRun` and validator entry points now borrow `const ValidationOptions&`
  instead of copying options per validation run.
- **Compile-time sorted `properties` & binary search
  (`src/schema/detail/compiler_storage.cpp`,
  `src/schema/detail/validator_helpers.cpp`)** — compiled `properties` tables
  are sorted by key at compile time, enabling `O(log N)` binary search on large
  property maps while preserving linear scan for small objects.
- **Flag-mode `validator_object` allocation elimination
  (`src/schema/detail/validator_object.cpp`)** — skips dead-path per-object
  annotation vector writes and allocations in `OutputFormat::flag` when
  annotation tracking is inactive.
- **Package version** — bumped to 0.9.0 in `CMakeLists.txt`,
  `include/oascpp/version.hpp`, and `README.md`.

### Tests

- Expanded `tests/test_schema.cpp` with large-object `properties` binary search
  coverage (existing, missing, and boundary property lookups).

## [0.8.0] - 2026-12-12

Zero-cost compile-time static bindings (`BindingTraits<T>` and `oascpp::decode<T>`)
with `-fno-rtti` support, zero-allocation `DecodeContext` path tracking, and
`Bindings`-free `openapi::Document::decode_*<T>` overloads.

### Added

- **Zero-cost compile-time static bindings (`oascpp/binding/static_binding.hpp`)** —
  header-only compile-time decoder dispatching directly via `BindingTraits<T>`
  specializations without runtime `Bindings` registration, `std::type_index`, or
  type-erased callbacks (usable with `-fno-rtti` when included directly):
  - `OASCPP_STATIC_BIND(Type, ...)` with `oascpp::static_field(name, &Type::member)`
  - `OASCPP_STATIC_ENUM(EnumType, ...)` with `oascpp::enum_entry(name, EnumType::val)`
  - `OASCPP_STATIC_VARIANT(VariantType, prop, ...)` with
    `oascpp::static_variant_case<Alt>(tag)` and `oascpp::variant_default<Alt>()`,
    including compile-time duplicate discriminator tag rejection via `static_assert`
  - Custom decoders via `BindingTraits<T>::decode(ValueView) -> Result<T>`
  - Free-function entry points `oascpp::decode<T>(ValueView)` and
    `oascpp::decode<T>(ValueView, const schema::CompiledSchema&, schema::SchemaId, DecodeOptions)`
    supporting primitives, `std::optional`, `std::vector`, associative maps,
    undiscriminated `oneOf` `std::variant`, and schema-aware `default` fallback.
- **`Bindings`-free `openapi::Document::decode_*<T>` overloads (`oascpp/openapi/document.hpp`)** —
  added static-binding overloads of `decode_schema<T>`, `decode_request_body<T>`,
  `decode_response_body<T>`, `decode_request_item<T>`, and `decode_response_item<T>`
  that omit `const Bindings&` and dispatch directly to `oascpp::decode<T>`.
- **`constexpr` binding descriptors (`oascpp/binding/types.hpp`)** —
  added `StaticField` / `static_field`, `EnumEntry` / `enum_entry`,
  `StaticVariantCase` / `static_variant_case`, and marked `variant_default<Alt>()`
  `constexpr`.

### Changed

- **Zero-allocation `DecodeContext` (`oascpp/binding/detail/decode_helpers.hpp`)** —
  replaced string-allocating path tracking with lightweight `std::string_view` /
  `std::size_t` path segments so decoding performs zero path allocations on the
  success path and materializes `ErrorPath` only when reporting diagnostics.
- **Umbrella header (`oascpp/binding.hpp`)** — now includes
  `oascpp/binding/static_binding.hpp` alongside `oascpp/binding/bindings.hpp`.
- **Package version** — bumped to 0.8.0 in `CMakeLists.txt`,
  `include/oascpp/version.hpp`, and `README.md`.

### Tests

- Added `OascppStaticBinding` (`tests/test_static_binding.cpp`) covering
  primitives, structs, nested containers/maps/optionals, `OASCPP_STATIC_ENUM`,
  custom `BindingTraits<T>::decode`, `OASCPP_STATIC_VARIANT` (discriminated +
  `variant_default`), `oneOf` variants, schema `default` fallback, and all
  `Bindings`-free `openapi::Document::decode_*<T>` overloads.

## [0.7.0] - 2026-12-12

OpenAPI 3.2 support backed by a data-driven `SpecProfile`, streaming item
validation and decoding (`itemSchema`), and discriminated-variant default
fallback (`variant_default<Alt>()`).

### Added

- **Data-driven `SpecProfile` & OpenAPI 3.2 compilation (`oascpp/openapi/document.hpp`)** —
  `openapi::Document::compile` now supports OpenAPI `3.2.x` alongside `3.0.x`
  and `3.1.x` (`SpecVersion::openapi_3_2`), driven by a single `SpecProfile`
  capability table (`src/openapi/detail/spec_profile.hpp`) instead of scattered
  version conditionals.
- **OpenAPI 3.2 document & object features** —
  - `$self` document base URI (used for relative `$ref` resolution when
    `CompileOptions::base_uri` is not explicitly overridden; rejected in 3.0/3.1).
  - `query` HTTP method and `additionalOperations` map for custom HTTP methods
    on `PathItem` (rejected in 3.0/3.1).
  - `components.mediaTypes` reusable Media Type Objects with `$ref` resolution
    (rejected in 3.0/3.1).
  - `itemSchema` on `MediaType` compiled into the shared schema graph for
    streaming payloads (rejected in 3.0/3.1).
  - `in: querystring` parameter location (`ParameterLocation::querystring`,
    rejected in 3.0/3.1).
- **Streaming item validation & decode pipeline (`oascpp/openapi/document.hpp`)** —
  added `validate_request_item`, `validate_response_item`,
  `decode_request_item<T>`, and `decode_response_item<T>` (each overloaded by
  `operation_id` and `method + path_template`), targeting `MediaType::item_schema`
  with automatic `AccessMode::request` / `AccessMode::response` defaults.
- **Discriminated-variant fallback (`oascpp/binding.hpp`)** —
  added `variant_default<Alt>()` for `Bindings::bind_variant`, selecting a
  fallback alternative when the discriminator property is missing or does not
  match any `variant_case` tag (aligning with OpenAPI 3.2
  `discriminator.defaultMapping`).

### Changed

- **Package version** — bumped to 0.7.0 in `CMakeLists.txt`,
  `include/oascpp/version.hpp`, and `README.md`.

### Tests

- Added `OascppOpenApi32` (`tests/test_openapi_3_2.cpp`) covering
  `SpecVersion::openapi_3_2`, `$self` base URI resolution, `query` +
  `additionalOperations`, `components.mediaTypes`, `itemSchema`,
  `in: querystring`, version-gating rejections in 3.0/3.1, and
  `validate_*_item` / `decode_*_item<T>`.
- Expanded `OascppBinding` (`tests/test_binding.cpp`) with `variant_default<Alt>()`
  missing-tag, unknown-tag, and non-string-discriminator tests.

## [0.6.0] - 2026-12-12

Strict OpenAPI 3.0 compatibility across the schema engine and OpenAPI document
compiler, direction-aware `required` relaxation for `readOnly`/`writeOnly`
properties, and structural cleanup across `include/` and `src/`.

### Added

- **Strict `Dialect::openapi30` schema profile (`oascpp/schema/dialect.hpp`)** —
  implements OpenAPI 3.0's JSON Schema subset within the single dialect-driven
  interpreter: boolean `exclusiveMinimum` / `exclusiveMaximum`, `nullable: true`,
  single-string `type` (rejecting `"null"` and type arrays), `$ref` overriding
  sibling keywords, single-schema `items`, and OpenAPI 3.0 extension keywords
  (`discriminator`, `xml`, `externalDocs`, `example`), while strictly rejecting
  JSON Schema 2020-12-only keywords (`prefixItems`, `unevaluatedProperties`,
  `unevaluatedItems`, `const`, `$defs`, `$dynamicRef`, `$dynamicAnchor`, etc.).
- **Strict OpenAPI 3.0 document compilation (`oascpp/openapi/document.hpp`)** —
  `openapi::Document::compile` now accepts both `3.0.x` and `3.1.x` documents,
  exposing `SpecVersion::openapi_3_0` / `SpecVersion::openapi_3_1` via
  `Document::spec_version()`. Under OpenAPI 3.0, schemas compile with
  `Dialect::openapi30`, `paths` is required, and 3.1-only fields
  (`jsonSchemaDialect`, `webhooks`, `components.pathItems`, `info.summary`,
  `license.identifier`) are rejected.
- **Direction-aware `required` relaxation** — when validating with
  `AccessMode::request`, `required` properties marked `readOnly: true` may be
  omitted; when validating with `AccessMode::response`, `required` properties
  marked `writeOnly: true` may be omitted. `AccessMode::none` preserves strict
  `required` enforcement.

### Changed

- **`include/` and `src/` structural cleanup** — split monolithic headers and
  implementation files into focused submodules (`include/oascpp/binding/`,
  `include/oascpp/schema/detail/format_*.hpp`, `src/core/`,
  `src/detail/{uri,json_pointer_nav}.*`, `src/openapi/detail/`, and
  `src/schema/detail/compiler_dialect.cpp`) and added external OpenAPI `$ref`
  document loading in `src/openapi/detail/compiler_references.cpp`.
- **Package version** — bumped to 0.6.0 in `CMakeLists.txt`,
  `include/oascpp/version.hpp`, and `README.md`.

### Tests

- Added `OascppSchemaOpenApi30` (`tests/test_schema_openapi30.cpp`) covering
  strict `Dialect::openapi30` keyword rules and direction-aware `required`
  relaxation, and expanded `OascppOpenApi` (`tests/test_openapi_document.cpp`)
  with OpenAPI 3.0 compilation, `SpecVersion` detection, 3.1-field rejection,
  and end-to-end request/response validation & decoding.

## [0.5.0] - 2026-12-11

Focused OpenAPI 3.1 end-to-end pipeline: **JSON / YAML → OpenAPI 3.1 Semantic
Model (`openapi::Document`) → JSON Schema Validation → C++ Struct Decoding
(`Bindings`)**, spanning P1–P4 while keeping the core library free of
third-party dependencies.

### Added

- **P1: Optional `yaml-cpp` adapter (`oascpp/adapters/yaml_cpp.hpp`)** —
  self-detecting header (`OASCPP_HAS_YAML_CPP`) that compiles to nothing when
  `yaml-cpp` is absent. Translates YAML documents into `ParsedDocument` via
  `parse` / `try_parse` with YAML 1.2 Core Schema scalar typing (null, bool,
  int64/uint64, finite double, string), preserving quoted scalars (`!` tag) as
  strings, rejecting non-scalar mapping keys, and enforcing a configurable
  nesting-depth limit.

- **P2: OpenAPI 3.1 semantic model & compiler (`oascpp/openapi/openapi.hpp`)** —
  `model.hpp` defines the semantic AST (`Info`, `Server`, `Parameter`,
  `MediaType`, `RequestBody`, `Response`, `Operation`, `PathItem`,
  `Discriminator`, `Components`) and `document.hpp` exposes `openapi::Document`:
  - `Document::compile(ParsedDocument, CompileOptions)` validates OpenAPI 3.1.x
    structure (`openapi` version, `info`, `paths`, `$ref` resolution for
    `parameters`, `requestBodies`, `responses`, `pathItems`, cycle detection)
    and compiles all `components.schemas` and inline operation schemas into a
    single memoised `schema::CompiledSchema` under the OpenAPI 3.1 dialect.
  - Lookups: `find_schema`, `find_operation(operation_id)`,
    `find_operation(method, path_template)`, and `find_path`.
  - Validation: `validate_schema`, `validate_request_body`, and
    `validate_response_body`, with request/response helpers automatically
    defaulting `AccessMode::none` to `AccessMode::request` /
    `AccessMode::response` and supporting exact status codes, `2XX`-style
    wildcards, and `default` responses.

- **P3: Full `Bindings` decoding features (`oascpp/binding.hpp`)** —
  - `bind`, `bind_enum`, `bind_custom`, and `bind_variant` return `Result<void>`
    and reject duplicate type registrations with `ErrorCode::invalid_value`.
  - Associative map decoding for `std::map<std::string, V>` and
    `std::unordered_map<std::string, V>` with recursive value decoding.
  - `bind_enum<E>({{"name", E::value}, ...})` for string-to-enum decoding with
    `ErrorCode::enum_mismatch` diagnostics.
  - `bind_custom<T>(fn)` for user-supplied `ValueView -> Result<T>` decoders
    (also composable inside `std::optional`, `std::vector`, maps, and variants).
  - Discriminated `bind_variant<Variant>(prop, variant_case<Alt>(tag), ...)`
    plus generic undiscriminated `std::variant<Ts...>` `oneOf` decoding
    (succeeds iff exactly one alternative decodes cleanly).
  - Schema-aware `default` value fallback via `DecodeOptions::apply_defaults`
    (default `true`) and
    `Bindings::decode<T>(value, compiled_schema, schema_id, options)`, walking
    `$ref` / `$dynamicRef` chains and `properties` schemas to apply compiled
    `default` annotations for missing object fields.

- **P4: One-step validate-and-decode pipeline (`openapi::Document`)** —
  `decode_schema<T>`, `decode_request_body<T>`, and `decode_response_body<T>`
  validate an instance against the target schema (with automatic
  request/response `AccessMode`) and, on success, decode into `T` with
  schema-aware `default` fallback in a single call.

### Changed

- **`examples/user_registration`** — migrated to `oascpp::openapi::Document`
  and `Document::decode_request_body<RegistrationRequest>` to demonstrate the
  one-step validate-and-decode pipeline.
- **Package version** — bumped to 0.5.0 in `CMakeLists.txt`,
  `include/oascpp/version.hpp`, and `README.md`.

### Tests

- Added `OascppYamlAdapter` (header-presence & conditional yaml-cpp tests),
  `OascppOpenApi` (model, compiler, `$ref` resolution, lookups, validation, and
  one-step decode), and expanded `OascppBinding` (maps, enums, custom decoders,
  discriminated & `oneOf` variants, and schema `default` fallback).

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
- **Optional regex and format modules** — `oascpp/schema/std_regex.hpp` (now
  `oascpp/regex/std.hpp`) and `oascpp/schema/formats.hpp` provide `PatternMatcher`
  and `FormatChecker` implementations; the core stays free of `<regex>`.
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
