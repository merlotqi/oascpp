# oascpp

`oascpp` is a static C++17 library for a focused OpenAPI 3.0 / 3.1 / 3.2 pipeline:

**JSON / YAML → `openapi::Document` → JSON Schema validation → C++ struct decoding**

The core has zero third-party dependencies. JSON and YAML parsers are optional,
self-detecting header adapters that translate their DOM into
`oascpp::ParsedDocument`; Eigen, GLM, and colorcpp bindings are likewise
optional. Everything above that point works on parser-independent
`oascpp::ValueView`.

## Documentation

| Document | What it covers |
| --- | --- |
| This README | Project overview, feature map, minimal examples, conventions |
| [BUILD.md](BUILD.md) | Build options, tests, conformance suite, benchmarks, sanitizers, examples |
| [INSTALL.md](INSTALL.md) | Install the static library and consume `oascpp::oascpp` from CMake |
| [CI.md](CI.md) | GitHub Actions CI/CD matrix, release flow, local reproduction |
| [docs/architecture](docs/architecture) | Architecture and design notes |
| [examples](examples) | Runnable end-to-end examples |

For local development, start with [BUILD.md](BUILD.md). To integrate the library
into another CMake project, start with [INSTALL.md](INSTALL.md).

## Status

Stable release, library version **1.0.0**.

- The JSON Schema 2020-12 engine passes the official `draft2020-12` suite in full,
  including the optional `ecmascript-regex` and `non-bmp-regex` suites.
- The OpenAPI 3.0 / 3.1 / 3.2 semantic model (including `webhooks`, intra-segment
  path templates, and media-type ranges), shared schema graph, validation, and
  validate-and-decode pipeline work end to end.
- Runtime bindings (`Bindings`) and `-fno-rtti` compile-time static bindings
  (`BindingTraits<T>`) are both available, with optional Eigen, GLM, and colorcpp
  codecs.
- `pattern` and `patternProperties` use a built-in linear-time ECMA-262 engine by
  default; the core has zero third-party dependencies and no `<regex>` dependency.

## Feature map

### Core

- `oascpp::ParsedDocument` — owning flat arena for one parsed document.
- `oascpp::ValueView` — borrowed, trivially copyable view with structural equality.
- `oascpp::DocumentBuilder` — parser-facing arena builder.
- `Result<T>` for cold fallible calls (with `operator->`, `operator*`, `value_or`, `map`);
  accumulating `ValidationResult` for hot paths with three-state `ValidationStatus`
  (`valid` / `invalid` / `incomplete`) and `ValidationResult::summary()`.
- JSON Pointer escaping helpers and `std::error_code`-based diagnostics with
  per-domain error enums.

### JSON Schema

- One interpreter for `draft2020_12`, `openapi31`, and strict `openapi30` dialects;
  dialect behavior is data-driven, not a second compiler.
- Owning `schema::Schema::compile()` for standalone schema validation and
  incremental `SchemaCompileSession` with memoised nodes and multiple entry points.
- Read-only `SchemaView` facade (`property()`, `item()`, `default_value()`,
  `source()`, type hints) over a shared-ownership `CompiledSchema`; internal SoA
  storage and compiler passes stay behind `oascpp::schema::detail`.
- Compile-time `$ref` resolution with legal cycles, anchors, dynamic anchors,
  `$dynamicRef`, and runtime dynamic scope.
- Per-resource dialect and vocabulary selection, extension vocabularies, and
  static type introspection for code generators.
- Transactional annotation log backing `unevaluatedProperties` and
  `unevaluatedItems`; `flag`, `basic`, and `detailed` output modes. `detailed`
  is oascpp's shallow diagnostic tree, and the Standard Output Format's
  hierarchical detailed and verbose forms are not currently supported.
- Standalone [`oascpp/regex`](include/oascpp/regex) module: engine-independent
  `MatchResult` / `Matcher` / `Evaluator` in
  [`oascpp/regex/match.hpp`](include/oascpp/regex/match.hpp), a linear-time
  ECMA-262 engine in [`oascpp/regex/ecma_262.hpp`](include/oascpp/regex/ecma_262.hpp),
  and an opt-in `std::regex` engine in
  [`oascpp/regex/std.hpp`](include/oascpp/regex/std.hpp). Both expose immutable,
  shareable compiled tables. The `std::regex` helpers are deprecated and remain
  for differential testing and for delegating constructs the built-in engine
  cannot run.
- JSON Schema `pattern` and `patternProperties` are built on that module:
  code-point semantics, Unicode general-category escapes (`\p{L}`, `\p{Nd}`, ...),
  no backtracking, and a compiled pattern table owned by each `CompiledSchema`.
  [`oascpp/schema/pattern.hpp`](include/oascpp/schema/pattern.hpp) adapts the
  regex callbacks to `ValidationOptions`; a plain `schema.validate(root)` checks
  patterns with no options, and the `make_strict_validation_options()` preset in
  [`oascpp/schema/presets.hpp`](include/oascpp/schema/presets.hpp) adds strict
  format assertions. Patterns the engine cannot evaluate (lookaround,
  backreferences, `\u{...}`, ...) return a distinct `unavailable` result and mark
  validation `incomplete` rather than producing a false failure; pass a fallback
  matcher through `make_ecma_262_validation_options(schema, fallback)` when full
  ECMA-262 coverage is required. The core stays free of `<regex>`, `<iostream>`,
  `<sstream>`, and third-party headers.
- `readOnly` / `writeOnly` assertions driven by request/response access mode.

### OpenAPI

- `SpecVersion` detection for OpenAPI `3.0.x`, `3.1.x`, and `3.2.x`.
- All component, parameter, request-body, response, and `itemSchema` schemas are
  compiled into one shared `schema::CompiledSchema`.
- Lookups by component name, `operationId`, or method + path template, returning
  lightweight `OperationView` and `Target` handles.
- Resolve a `Target` once (`doc->operation("registerUser")->request_body("application/json")`),
  then call `target->validate()` or `target->decode<T>()` per request/response
  using the document's default validation options.
- OpenAPI 3.2 support: `$self` base URI, `query`, `additionalOperations`,
  `components.mediaTypes`, `itemSchema`, and `in: querystring`.
- Streaming item helpers require `itemSchema` and never fall back to the whole-body
  schema.

### Bindings

- Runtime `Bindings`: structs, primitives, optionals, vectors, maps, enums,
  custom decoders, discriminated variants, and `oneOf` variants, with startup
  completeness checks via `Bindings::verify<T>()`.
- Compile-time `BindingTraits<T>`: zero runtime registration, `-fno-rtti`
  compatible, direct `oascpp::decode<T>()`.
- Unified `field()` and `variant_case()` descriptors shared by both runtime and
  static bindings.
- Built-in standard value decoding for `std::filesystem::path` (UTF-8 JSON
  string, lexical conversion only), `std::chrono::duration` (numeric count in
  the duration's native period), and `std::chrono::system_clock::time_point`
  (RFC 3339 date-time string normalized to UTC). These work directly in fields
  and containers without custom registration.
- Extensible value codecs for small stack values: compile-time
  `BindingValueCodec<T>` specialisations and runtime `bind_inline_codec<T>()`,
  `bind_fixed_array()`, and `bind_fixed_matrix()`. The structural guard bounds
  target and scratch storage and rejects types with non-trivial destruction.
- Optional Eigen, GLM, and colorcpp integrations in
  [`oascpp/binding/ext.hpp`](include/oascpp/binding/ext.hpp). They are opt-in:
  include `ext.hpp` (or an individual `ext/<library>.hpp` header) explicitly
  after `<oascpp/binding.hpp>` or `<oascpp/binding/static_binding.hpp>`; the
  binding headers never include them. Each extension header compiles to nothing
  when its dependency is not on the include path, and `OASCPP_HAS_EIGEN`,
  `OASCPP_HAS_GLM`, and `OASCPP_HAS_COLORCPP` can be predefined to 0 or 1 to
  override detection. They decode fixed-size vectors, matrices, and Eigen
  arrays without an intermediate heap container, and colorcpp color values
  from CSS Color 4 strings or channel arrays.
- Schema-aware missing-property fallback from compiled `default` annotations.
- `DecodeResult<T>` carries either the decoded value or `ValidationResult`
  diagnostics (`error()` / `diagnostics()`), with `operator->`, `operator*`,
  `value_or`, and `map`.
- Concurrency: once built, a `const CompiledSchema`, `ValidationOptions` (with
  its precompiled regex table), `openapi::Document` / `Target`, and a fully
  populated `const Bindings` registry are read-only and safe to share across
  threads; per-call state lives in per-call `DecodeContext`s, so validation and
  decode need no locks. See [examples/concurrent_requests](examples/concurrent_requests)
  and the `BM_Concurrent*` thread-scaling benchmark rows.

### Adapters

- [`oascpp/adapters/nlohmann_json.hpp`](include/oascpp/adapters/nlohmann_json.hpp)
- [`oascpp/adapters/yaml_cpp.hpp`](include/oascpp/adapters/yaml_cpp.hpp) —
  YAML 1.2 Core Schema scalar typing

Both are opt-in and self-detecting, and provide `parse()`, `try_parse()`, and
one-step `load_schema()` / `load_openapi()` loaders. Without the third-party
header, the adapter compiles to nothing.

## Error model

Errors use `std::error_code` with domain-specific enums:

| Header | Enum | Domain |
| --- | --- | --- |
| [`oascpp/error.hpp`](include/oascpp/error.hpp) | `CoreError` | parsing, arena shape, invalid values, depth/cycle limits |
| [`oascpp/schema/error.hpp`](include/oascpp/schema/error.hpp) | `schema::SchemaError` | schema compilation and keyword validation |
| [`oascpp/openapi/error.hpp`](include/oascpp/openapi/error.hpp) | `openapi::OpenApiError` | operation / media type / response resolution |
| [`oascpp/binding/error.hpp`](include/oascpp/binding/error.hpp) | `BindingError` | binding registration and decode |

`Error::code` and `ValidationError::code` are `std::error_code`; the enums
convert implicitly through `make_error_code()` and `std::is_error_code_enum`.
Use `ErrorCondition` for coarse matching across domains:

```cpp
if (result.error().code == oascpp::ErrorCondition::validation_error) {
  // Any schema validation failure, regardless of the exact keyword.
}
```

Custom error categories are preserved. A `bind_custom<T>()` callback may return
`Error{my_category_code, "..."}`, and the same `std::error_code` reaches
`DecodeResult<T>` and `ValidationError::code`.

## Quick start

### Parse and inspect a document

```cpp
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/oascpp.hpp>

auto parsed = oascpp::adapters::nlohmann_json::try_parse(
    R"({"info": {"title": "pets"}})");
if (!parsed) {
  // Inspect parsed.error().code and parsed.error().message.
  return;
}

const oascpp::ValueView title = parsed->root().find("info").find("title");
if (title.is_string()) {
  std::string_view text = title.as_string();
}
```

A document can also be built without a parser backend:

```cpp
oascpp::DocumentBuilder builder;
const auto root = builder.make_object();
builder.append_member(root, "count", builder.make_integer(3));
const oascpp::ParsedDocument document = builder.finish();
```

### Validate and decode an OpenAPI request

```cpp
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/adapters/yaml_cpp.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/presets.hpp>

oascpp::openapi::CompileOptions opts;
opts.validation_options = oascpp::schema::make_strict_validation_options();

auto doc = oascpp::adapters::yaml_cpp::load_openapi(yaml_text, std::move(opts));
if (!doc) {
  return;
}

auto op = doc->operation("registerUser");
if (!op) {
  return;
}
auto target = op->request_body("application/json");
if (!target) {
  return;
}

auto payload = oascpp::adapters::nlohmann_json::try_parse(json_body);
if (!payload) {
  return;
}

// RegistrationRequest uses BindingTraits<T> here (or pass a Bindings instance).
// Request access mode is applied automatically by request_body().
auto req = target->decode<RegistrationRequest>(payload->root());
if (!req) {
  // Inspect req.error().status() or log req.error().summary().
  return;
}
```

For the smallest end-to-end example, see
[examples/quickstart](examples/quickstart). It loads a tiny OpenAPI document,
resolves one `Target`, and decodes valid/invalid JSON inputs with static bindings.

If your OpenAPI document has no `paths` and only declares reusable schemas, see
[examples/quickstart_schema_only](examples/quickstart_schema_only). It uses
`Document::schema_target("SchemaName")` instead of resolving an operation and
request body.

The `user_registration` example shows the full flow, including binding
registration, validation options, and case-driven inputs. See
[examples/user_registration](examples/user_registration).

For the runtime `Bindings` registry specifically, see
[examples/runtime_bindings](examples/runtime_bindings). It registers one C++
struct twice — camelCase names for the `Order` schema, snake_case names for
`LegacyOrder` — decodes both wire formats into the same type, and shows
`Bindings::verify<T>()` rejecting an incomplete registry at startup. A
compile-time `BindingTraits<T>` specialisation cannot express this, because a
type has exactly one field map.

For custom value types, see [examples/custom_bindings](examples/custom_bindings).
It gives a color, a brightness range, a column-major matrix, and a firmware
version compile-time `BindingValueCodec` specialisations, so the whole request
can be decoded through `OASCPP_STATIC_BIND` without a registry. The same example
also registers runtime overrides with `bind_inline_codec()`, `bind_fixed_matrix()`,
and `bind_custom()`, then checks that both paths decode valid inputs to the same
value.

For color values, see [examples/colorcpp_theme](examples/colorcpp_theme). It
decodes CSS Color 4 strings and channel arrays directly into
`colorcpp::core::rgba8_t` / `rgbf_t` values, then blends and converts them with
colorcpp.

For a linear algebra endpoint, see
[examples/request_linear_algebra](examples/request_linear_algebra). A frontend
payload carries plain JSON arrays for a 3x3 matrix, a 3D translation vector, and
a batch of 3D points. The C++ struct stores them as `Eigen::Matrix3d`,
`Eigen::Vector3d`, and `std::vector<Eigen::Vector3d>`, and the endpoint computes
the transformed points with Eigen.

For a thread pool sharing one compiled document, see
[examples/concurrent_requests](examples/concurrent_requests). It resolves the
`submitOrder` request `Target` and builds one `const Bindings` registry at
startup, then runs a worker pool that validates and decodes the same request
stream through both the compile-time and runtime decode paths, checking every
result against a single-threaded reference.

### Pattern validation

`pattern` and `patternProperties` work with no extra setup: the compiled schema
owns its pattern table, and a plain `schema.validate(root)` checks them.

```cpp
#include <oascpp/schema/pattern.hpp>
#include <oascpp/regex/std.hpp>  // opt-in fallback only

// Full ECMA-262 coverage: delegate constructs the built-in engine cannot run.
// CompiledStdTable is the non-deprecated way to build a std::regex fallback.
auto fallback = oascpp::regex::CompiledStdTable(schema.compiled().patterns()).into_matcher();
auto options = oascpp::schema::make_ecma_262_validation_options(schema.compiled(), fallback);
const auto result = schema.validate(instance.root(), options);
```

The `make_std_matcher()` helpers in `oascpp/regex/std.hpp` still work but are
deprecated in favour of the ECMA-262 engine.

Without a fallback, an unsupported pattern leaves the result `incomplete` with
no `string_pattern` error — the validator reports that it could not decide the
keyword instead of guessing. Supplying a fallback resolves those patterns and
restores a `valid` / `invalid` result. An explicit `pattern_matcher` or
`pattern_evaluator` in `ValidationOptions` still overrides the default engine;
`pattern_evaluator` wins when both are set because it can express `unavailable`.

## Repository layout

| Path | Purpose |
| --- | --- |
| `include/oascpp/` | Public headers |
| `src/core/` | Arena, builder, error, and pointer implementation |
| `src/schema/` | Schema compiler, validator, registry, and introspection |
| `include/oascpp/regex/` | Standalone ECMA-262 and opt-in std::regex public headers |
| `src/regex/` | ECMA-262 compiler, matcher, and table implementation |
| `src/openapi/` | OpenAPI lowering and `Document` query surface |
| `tests/` | Unit tests and optional conformance runner |
| `examples/` | Runnable examples and their OpenAPI/data fixtures |
| `benchmarks/` | Optional micro-benchmark suite |
| `fuzz/` | Optional libFuzzer harnesses and their seed corpora |
| `docs/` | Architecture and design documents |
| `cmake/` | Installed package configuration template |

The umbrella header is [`oascpp/oascpp.hpp`](include/oascpp/oascpp.hpp).
OpenAPI users normally include
[`oascpp/openapi/openapi.hpp`](include/oascpp/openapi/openapi.hpp); binding users
include [`oascpp/binding.hpp`](include/oascpp/binding.hpp) or
[`oascpp/binding/static_binding.hpp`](include/oascpp/binding/static_binding.hpp).

## Conventions

- Types, templates, and concepts: `PascalCase`
- Functions, member functions, variables, and enumerators: `snake_case`
- Macros: `OASCPP_` prefix; file names: `snake_case`
- Namespaces: `oascpp`; implementation details in `oascpp::detail`
- Validation hot paths do not throw; failures accumulate in `ValidationResult`
- `-fno-rtti` is supported for the whole library, including `<oascpp/openapi/openapi.hpp>`: only the runtime `Bindings` registry and its `Target::decode<T>(..., bindings)` overloads need RTTI. `<oascpp/binding/bindings.hpp>` (and therefore the umbrella `<oascpp/binding.hpp>`) stops at an `#error` under `-fno-rtti`; include `<oascpp/binding/static_binding.hpp>` directly instead
- `-fno-exceptions` is supported for the whole library: use `DocumentBuilder::try_append()` / `try_append_member()` for recoverable errors; the throwing `append()` / `append_member()` wrappers abort on invalid links when exceptions are disabled

## Roadmap

1. ~~Complete JSON Schema 2020-12 conformance using the official test suite~~
2. ~~Add OpenAPI 3.1 semantic model, YAML adapter, and full C++ binding pipeline~~
3. Add HTTP path matching, parameter serialization, and request/response content negotiation
4. Add security requirements and external OpenAPI `$ref` loading

## License

MIT. See [LICENSE](LICENSE).
