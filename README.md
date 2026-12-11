# oascpp

Static C++17 library implementing a focused OpenAPI 3.0 / 3.1 / 3.2 pipeline:
**JSON / YAML → OpenAPI 3.0 / 3.1 / 3.2 Semantic Model (`openapi::Document`) → JSON Schema Validation → C++ Struct Decoding (`Bindings`)**.
Template-based bindings and optional parser adapters remain header-only and
self-detecting, so the core library keeps zero third-party dependencies.

The core never depends on a specific JSON or YAML parser: backend adapters
translate into `oascpp::ParsedDocument`, which feeds both the JSON Schema
engine (`draft2020-12`, `openapi31`, `openapi30`) and the OpenAPI 3.0 / 3.1 / 3.2
document compiler.

## Status

Pre-alpha (library version 0.9.0). The JSON Schema 2020-12 engine passes the
official `draft2020-12` validation suite in full, and the OpenAPI 3.0 / 3.1 / 3.2
semantic model + validate-and-decode pipeline is available end-to-end. Available today:

- `oascpp/value.hpp` — arena value model (`ParsedDocument`, `ValueView`, `deep_equal`)
- `oascpp/document_builder.hpp` — arena builder used by adapters and tests
- `oascpp/json_pointer.hpp` — RFC 6901 escaping helpers
- `oascpp/error.hpp` — `ErrorCode`, `ErrorPath`, `ValidationError`, `ValidationResult`
- `oascpp/result.hpp` — `Result<T>` for cold, single-error entry points
- `oascpp/schema/schema.hpp` — JSON Schema compiler and validator, plus the
  owning `schema::Schema` wrapper; components live in
  `oascpp/schema/{dialect,compiled_schema,compiler,validator,inspect}.hpp`.
- `oascpp/schema/inspect.hpp` — static type hints and member-schema lookup over a
  compiled graph, for code generators and coercion layers.
- `oascpp/schema/registry.hpp` — `SchemaRegistry` and the `DocumentLoader` seam for
  multi-document compilation
- `oascpp/schema/output.hpp` — `OutputFormat`, `Annotation`, `EvaluationResult`
- `oascpp/schema/std_regex.hpp` — opt-in `<regex>` `PatternMatcher`
- `oascpp/schema/formats.hpp` — opt-in pure C++17 `FormatChecker`
- `oascpp/openapi/openapi.hpp` — OpenAPI 3.0 / 3.1 / 3.2 semantic model (`model.hpp`)
  and compiled `openapi::Document` (`document.hpp`) with `SpecVersion`
  detection, `$self` base URI resolution, `query` + `additionalOperations`,
  `components.mediaTypes`, `itemSchema` streaming item validation/decoding,
  `in: querystring`, schema/operation lookups, request/response validation, and
  one-step validate-and-decode
- `oascpp/binding.hpp` — type-safe C++ struct decoding: both runtime-registered
  (`Bindings`) and zero-cost compile-time (`oascpp/binding/static_binding.hpp`,
  `BindingTraits<T>`, `oascpp::decode<T>`, `-fno-rtti` compatible), supporting
  maps, enums, custom decoders, discriminated (`variant_case` /
  `static_variant_case` + `variant_default`) & `oneOf` `std::variant`, and
  schema-aware `default` value fallback
- `oascpp/adapters/nlohmann_json.hpp` — optional self-detecting `nlohmann/json` adapter
- `oascpp/adapters/yaml_cpp.hpp` — optional self-detecting `yaml-cpp` adapter
  (YAML 1.2 Core Schema scalar typing)

Not implemented yet: HTTP path matching, parameter serialization/deserialization,
content negotiation, security scheme evaluation, and arbitrary-precision arithmetic.

### Schema engine notes

- One interpreter serves every dialect; `DialectProfile` is data, not a second
  compiler. `draft2020_12`, `openapi31`, and strict `openapi30` are supported
  today; other dialects report `unsupported_dialect` instead of silently
  mis-validating.
- `Dialect::openapi30` implements OpenAPI 3.0's JSON Schema subset: boolean
  `exclusiveMinimum` / `exclusiveMaximum`, `nullable: true`, single-string
  `type` (no `"null"` or type arrays), `$ref` overrides siblings, `items` as a
  single schema, `additionalProperties` as boolean or schema, and rejection of
  2020-12-only keywords (`prefixItems`, `unevaluatedProperties`,
  `unevaluatedItems`, `const`, `$defs`, `$dynamicRef`, etc.).
- `Dialect::auto_detect` reads the root `$schema` and, for a custom meta-schema,
  reads `$vocabulary` to decide which keyword families are active. An unknown
  vocabulary declared as required fails compilation with `unsupported_dialect`.
- `$ref` is resolved at compile time and cycles are legal. External references
  resolve through embedded `$id` resources, a caller-supplied `SchemaRegistry`,
  or a synchronous `DocumentLoader`; anything unresolved is a compile error.
- `$anchor`, `$dynamicAnchor` and `$dynamicRef` are implemented, including the
  runtime dynamic scope (outermost resource first) and the static fallback.
- `unevaluatedProperties` and `unevaluatedItems` are enforced through a flat,
  transactionally rolled-back annotation log. `anyOf` evaluates every branch so
  later branches can still annotate properties.
- `EvaluationResult` exposes that log plus the Standard Output Format:
  `OutputFormat::flag` (fastest), `basic` (flat list) and `detailed` (tree).
  `OutputFormat::flag` skips annotation bookkeeping and per-object annotation
  allocations entirely unless the schema uses `unevaluated*`.
- Hot-path zero-allocation optimizations: `detail::SmallVector<T, N>` inline
  stack buffers back the validator instance path, dynamic-scope stack, and
  `DecodeContext` path; `ValidationRun` borrows `const ValidationOptions&`
  without copying; and compiled `properties` tables are sorted at compile time
  for binary search on large object schemas.
- Integer constraints and integer equality preserve the stored 64-bit value.
  `multipleOf` uses exact integer arithmetic when both operands are integers and
  falls back to `fmod` when the floating-point quotient would overflow.
- `format` is an annotation by default, per 2020-12. Set
  `ValidationOptions::format_assertion`, or use a dialect whose meta-schema
  enables the `format-assertion` vocabulary, to turn it into an assertion.
- `pattern` needs `ValidationOptions::pattern_matcher`; without one an applicable
  keyword leaves `ValidationResult::complete()` false rather than reporting a
  successful validation. The core stays free of `<regex>`.
- `propertyNames` validates names through a scratch document so there is exactly
  one interpretation path.
- `ValidationOptions::max_errors` limits stored diagnostics without changing
  whether validation succeeds, and validation errors include a schema pointer.

### Schema foundations for API backends

- **Incremental compilation.** `SchemaCompileSession` registers documents by URI
  (`add_document`) and schema entry points (`add_entry`,
  `add_entry_by_reference`) into one memoised graph; `finish()` returns the
  `CompiledSchema`. A `$ref` that targets an already-registered entry reuses that
  exact node instead of compiling a second copy.
- **Validating from any entry point.** `Validator::validate(SchemaId, ValueView)`
  and `evaluate(SchemaId, ValueView)`, plus the matching free functions, run the
  graph starting at that entry. A handle that is not part of the graph fails with
  `ErrorCode::schema_invalid` instead of mis-dispatching.
- **Per-resource dialects.** Dialect and vocabulary set belong to each
  `SchemaResource`, not to the graph. A resource takes its `$schema` when it
  declares one, otherwise inherits from the lexically enclosing resource, otherwise
  uses `CompileOptions::default_dialect` (`auto_detect` there falls back to
  `CompileOptions::dialect`). `CompiledSchema::resource_profile` and
  `resource_vocabularies` expose the result, and keyword readers and the validator
  consult the node's own resource.
- **Extension vocabularies.** `CompileOptions::extension_vocabularies` registers
  `{uri, keywords}` pairs whose keywords are captured verbatim as annotations and
  never change validation outcome. The OpenAPI 3.1 base vocabulary
  (`discriminator`, `xml`, `externalDocs`, `example`) is built in and active
  for every `openapi31` resource; `CompiledSchema::keyword_value` reads the
  captured values. A meta-schema that requires an unregistered vocabulary fails
  compilation with `unsupported_dialect`.
- **Static type introspection.** `oascpp/schema/inspect.hpp` computes
  `type_hint(graph, id)` — a sound over-approximation reported as `never`,
  `nullable`, or a `TypeBit` mask where 0 means "any" — plus
  `property_schemas` and `item_schemas` for member lookup. It is meant for code
  generators and coercion layers that must not run a validation pass.
- **Direction-aware access keywords.** `ValidationOptions::access_mode` turns
  `readOnly` / `writeOnly` into assertions for one direction of an exchange:
  `AccessMode::request` rejects read-only properties with
  `object_read_only_property` and relaxes `required` checks for properties
  marked `readOnly: true`, while `AccessMode::response` rejects write-only ones
  with `object_write_only_property` and relaxes `required` checks for properties
  marked `writeOnly: true`. Access annotations roll back with a failed
  composition branch, so `anyOf` still lets a non-read-only branch match. The
  default, `AccessMode::none`, keeps both keywords as plain annotations.

## Examples

`examples/` holds one folder per case; each folder has an `openapi.json`, a
`data/` directory and a `main.cpp` runner that CMake registers as a CTest
target.

- `examples/petstore/` — an OpenAPI 3.1 Petstore description.
  `schemas/location.json` is registered as a second document with
  `SchemaCompileSession::add_document`, so a component can `$ref` an external
  schema resource. `data/petstore-cases.json` holds validation cases — schema
  pointer, access direction, expected `ErrorCode` name, inline instance — and
  static introspection checks. `main.cpp` compiles each referenced component
  once, validates the instances with `AccessMode::request` /
  `AccessMode::response`, and prints PASS/FAIL with the first error path.
- `examples/user_registration/` — compiles an OpenAPI 3.1 document with
  `oascpp::openapi::Document::compile`, then validates and decodes registration
  requests in one step via `Document::decode_request_body<RegistrationRequest>`
  (with `AccessMode::request`, `format_assertion`, and the standard regex
  matcher) and prints the stored record. Each file under `data/` is one case:
  `valid-*.json` must validate and decode, `invalid-<error_code>.json` must
  fail with that `ErrorCode`.
- JSON files follow the Prettier configuration in `.prettierrc.json`; check
  formatting with `npx prettier --check "**/*.json"`.

Build with `-DOASCPP_BUILD_EXAMPLES=ON` (the default) and run the registered test:

```
ctest --test-dir build -R oascpp_example --output-on-failure
```

or run one example directly:

```
build/examples/oascpp_example_user_registration \
  examples/user_registration/openapi.json examples/user_registration/data
```

## Requirements

- a C++17 compiler
- CMake 3.16 or newer to build the tests
- Git and network access on the first test configure; CMake FetchContent downloads
  GoogleTest 1.16.0, plus nlohmann/json and the JSON Schema test suite when the
  conformance runner is enabled
- link applications against the exported `oascpp::oascpp` static-library target
- optionally [nlohmann/json](https://github.com/nlohmann/json) and/or
  [yaml-cpp](https://github.com/jbeder/yaml-cpp); without them the corresponding
  adapter headers compile to nothing

## Building the tests

```sh
cmake -S . -B build -DOASCPP_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The build produces a static `oascpp` library. Installed CMake consumers link
against `oascpp::oascpp`, which also provides the public include directory and
C++17 requirement.

For an AddressSanitizer + UndefinedBehaviorSanitizer build, configure a separate
tree with `-DOASCPP_ENABLE_SANITIZERS=ON`; the option adds
`-fsanitize=address,undefined` to the library target and therefore to its
consumers. MSVC implements only AddressSanitizer, and every static library linked
into the tests, GoogleTest included, must be built with the same flag, so that
tree also needs `-DCMAKE_CXX_FLAGS=/fsanitize=address`.

## Conformance tests

The official [JSON Schema Test Suite](https://github.com/json-schema-org/JSON-Schema-Test-Suite)
is wired in as an optional second test target. It is off by default because it
adds two FetchContent downloads.

```sh
cmake -S . -B build -DOASCPP_BUILD_TESTS=ON -DOASCPP_BUILD_CONFORMANCE_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Point `-DOASCPP_CONFORMANCE_SUITE_DIR=<path>` at an existing checkout to skip the
suite download. The runner pins the last upstream revision that still ships the
classic `tests/draft2020-12/` layout.

Every required `draft2020-12` file must pass with no skips. Optional suites are
run as well; the runner holds an explicit, documented `GTEST_SKIP` list for
behaviour that is out of scope: arbitrary-precision `bignum`, IDN/IRI Unicode
domain formats, IDNA punycode host-name labels, full RFC 3986 authority grammar
for `uri`/`uri-reference`, RFC 6570 `uri-template`, and ECMAScript regex features
`std::regex` does not implement. Individual cases can be isolated with
`--gtest_filter='Draft202012/ConformanceTest.validates/unevaluatedProperties_*'`.

## Benchmarks

An optional Google Benchmark suite (`oascpp_benchmarks`, off by default)
measures validation and decode hot paths (flag-mode validation, large-object
`properties` lookup, dynamic `Bindings` vs. compile-time `oascpp::decode<T>`,
and `openapi::Document` validate-and-decode) alongside custom `allocs/op` and
`bytes/op` counters. CMake uses an installed `benchmark` package if found, or
fetches `google/benchmark` v1.9.1 via `FetchContent`. Enable it with
`-DOASCPP_BUILD_BENCHMARKS=ON`:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DOASCPP_BUILD_BENCHMARKS=ON
cmake --build build --target oascpp_benchmarks
./build/benchmarks/oascpp_benchmarks
```

Standard Google Benchmark flags such as `--benchmark_filter=BM_Decode` and
`--benchmark_format=json` are supported.

## Usage

```cpp
#include <oascpp/oascpp.hpp>
#include <oascpp/adapters/nlohmann_json.hpp>

const oascpp::ParsedDocument document =
    oascpp::adapters::nlohmann_json::parse(R"({"info": {"title": "pets"}})");

const oascpp::ValueView title = document.root().find("info").find("title");
if (title.is_string()) {
  use(title.as_string());
}
```

Without a backend, documents are built directly:

```cpp
oascpp::DocumentBuilder builder;
const auto root = builder.make_object();
builder.append_member(root, "count", builder.make_integer(3));
const oascpp::ParsedDocument document = builder.finish();
```

### OpenAPI 3.0 / 3.1 / 3.2 pipeline (JSON / YAML → Document → Validate → Decode)

```cpp
#include <oascpp/adapters/yaml_cpp.hpp>  // or nlohmann_json.hpp
#include <oascpp/binding.hpp>
#include <oascpp/openapi/openapi.hpp>

auto parsed_spec = oascpp::adapters::yaml_cpp::try_parse(yaml_text);
auto doc = oascpp::openapi::Document::compile(std::move(*parsed_spec));

// Inspect detected version:
// SpecVersion::openapi_3_0, SpecVersion::openapi_3_1, or SpecVersion::openapi_3_2
auto ver = doc->spec_version();

// One-step validate (AccessMode::request by default) + decode with schema defaults:
// Uses Bindings (runtime registry) or omits it for compile-time BindingTraits<T>:
auto req = doc->decode_request_body<RegistrationRequest>(
    "registerUser", "application/json", payload.root());

// OpenAPI 3.2 streaming item validation + decode (via mediaType.itemSchema):
auto item = doc->decode_response_item<Event>(
    "streamEvents", 200, "application/x-ndjson", chunk.root(), bindings);
```

`oascpp::openapi::Document` detects OpenAPI `3.0.x`, `3.1.x`, and `3.2.x`
(exposed via `spec_version()` as `SpecVersion::openapi_3_0`,
`SpecVersion::openapi_3_1`, or `SpecVersion::openapi_3_2`), selects
`Dialect::openapi30` or `Dialect::openapi31` accordingly, compiles all
`components.schemas` and inline operation schemas (parameters, request bodies,
responses, and `itemSchema`) into a single memoised `schema::CompiledSchema`,
resolves local and external OpenAPI `$ref`s, and provides:

- OpenAPI 3.2 features: `$self` document base URI resolution, `query` HTTP
  method and `additionalOperations` custom HTTP methods on Path Items,
  `components.mediaTypes` reusable media type objects, `itemSchema` on
  `MediaType` for streaming payloads, and `in: querystring` parameter location
- Lookups: `find_schema(name)`, `find_operation(operation_id)`,
  `find_operation(method, path_template)`, `find_path(path_template)`
- Validation: `validate_schema(...)`, `validate_request_body(...)`,
  `validate_response_body(...)`, `validate_request_item(...)`,
  `validate_response_item(...)` (request/response helpers automatically default
  `AccessMode::none` to `request`/`response`)
- One-step validate + decode: `decode_schema<T>(...)`,
  `decode_request_body<T>(...)`, `decode_response_body<T>(...)`,
  `decode_request_item<T>(...)`, `decode_response_item<T>(...)` (each available
  both with a `const Bindings&` parameter and as a `Bindings`-free overload
  dispatching to compile-time `BindingTraits<T>`)

### Binding validated JSON/YAML to C++ types

Define the types in an application header. Register their bindings once at
startup (each registration returns `Result<void>` and rejects duplicate types):

```cpp
// user_bindings.cpp
#include <oascpp/binding.hpp>
#include "user.hpp"

void register_user_bindings(oascpp::Bindings& bindings) {
  using oascpp::field;
  using oascpp::variant_case;

  bindings.bind_enum<Role>({{"admin", Role::admin}, {"member", Role::member}});
  bindings.bind_custom<Timestamp>([](oascpp::ValueView v) -> oascpp::Result<Timestamp> {
    return parse_iso8601(v);
  });
  bindings.bind<User::Address>(field("postalCode", &User::Address::postcode));
  bindings.bind<User>(field("home", &User::home),
                      field("addresses", &User::addresses),
                      field("labels", &User::labels),   // std::map / std::unordered_map
                      field("role", &User::role));
  bindings.bind_variant<Notification>(
      "kind", variant_case<EmailNotification>("email"),
      variant_case<SmsNotification>("sms"),
      oascpp::variant_default<FallbackNotification>());
}
```

Supported `Bindings` features:

- **Structs & primitives** — `bind<T>(field(...), ...)` (or `OASCPP_BIND`),
  integers with exact range checks, floating-point, `bool`, `std::string`.
- **Containers & optionals** — `std::optional<T>` (missing or `null` →
  `std::nullopt`), `std::vector<T>`, and associative maps
  `std::map<std::string, V>` / `std::unordered_map<std::string, V>`.
- **Enums** — `bind_enum<E>({{"name", E::value}, ...})` decodes JSON strings to
  C++ enums and reports `ErrorCode::enum_mismatch` on unknown values.
- **Custom decoders** — `bind_custom<T>(fn)` registers a callback
  `ValueView -> Result<T>` for domain types (dates, UUIDs, decimals, etc.).
- **Variants (`oneOf` / discriminated unions)** — `bind_variant<V>(prop,
  variant_case<Alt>(tag), ...)` dispatches in O(1) on a discriminator property
  and supports an optional `variant_default<Alt>()` fallback when the
  discriminator property is absent or unrecognized (matching OpenAPI 3.2
  `discriminator.defaultMapping`); unregistered `std::variant<Ts...>` fields
  automatically try each alternative and require exactly one match (`oneOf`
  semantics).
- **Schema `default` fallback** — calling
  `bindings.decode<T>(value, compiled_schema, schema_id, options)` (or using
  `openapi::Document::decode_*`) fills missing object properties from the
  compiled schema's `default` annotation when `DecodeOptions::apply_defaults`
  is `true` (the default).

Bound types must be default-constructible and their mapped members writable.
The decoder returns a `DecodeResult<T>` carrying either the decoded value or
diagnostics with JSON Pointer paths.

#### Zero-cost compile-time static bindings (`-fno-rtti` compatible)

For zero runtime registration overhead, direct inlined dispatch, and `-fno-rtti`
compatibility (include `<oascpp/binding/static_binding.hpp>` directly to avoid
pulling in `<typeindex>` / `Bindings`), specialize `oascpp::BindingTraits<T>`
with the `OASCPP_STATIC_*` macros and decode via `oascpp::decode<T>` or the
`Bindings`-free `openapi::Document::decode_*<T>` overloads:

```cpp
#include <oascpp/binding/static_binding.hpp>

OASCPP_STATIC_ENUM(Role,
    oascpp::enum_entry("admin", Role::admin),
    oascpp::enum_entry("member", Role::member));

OASCPP_STATIC_BIND(User::Address,
    oascpp::static_field("postalCode", &User::Address::postcode));

OASCPP_STATIC_BIND(User,
    oascpp::static_field("home", &User::home),
    oascpp::static_field("addresses", &User::addresses),
    oascpp::static_field("labels", &User::labels),
    oascpp::static_field("role", &User::role));

OASCPP_STATIC_VARIANT(Notification, "kind",
    oascpp::static_variant_case<EmailNotification>("email"),
    oascpp::static_variant_case<SmsNotification>("sms"),
    oascpp::variant_default<FallbackNotification>());

// Custom decoders specialize BindingTraits<T>::decode(ValueView) -> Result<T>:
template <>
struct oascpp::BindingTraits<Timestamp> {
  static oascpp::Result<Timestamp> decode(oascpp::ValueView v) {
    return parse_iso8601(v);
  }
};

// Decode directly (no Bindings instance needed):
auto user = oascpp::decode<User>(payload.root());
auto with_defaults = oascpp::decode<User>(payload.root(), compiled_schema, schema_id);

// Or validate + decode directly on openapi::Document without Bindings:
auto req = doc->decode_request_body<User>("createUser", "application/json", payload.root());
```

Duplicate discriminator tags in `OASCPP_STATIC_VARIANT` are rejected at compile
time via `static_assert`, and `DecodeContext` tracks JSON Pointer path segments
without heap allocation on the success path.

## Layout

| Header | Purpose |
| --- | --- |
| `oascpp/value.hpp` | arena model, `ValueView` |
| `oascpp/document_builder.hpp` | `DocumentBuilder` |
| `oascpp/json_pointer.hpp` | pointer token escaping |
| `oascpp/error.hpp` | error codes, paths, results |
| `oascpp/result.hpp` | `Result<T>` |
| `oascpp/binding.hpp` | C++ struct/enum/map/variant/custom decoder umbrella (`Bindings` + static bindings) |
| `oascpp/binding/static_binding.hpp` | zero-cost compile-time bindings (`BindingTraits<T>`, `oascpp::decode<T>`, `-fno-rtti`) |
| `oascpp/openapi/openapi.hpp` | OpenAPI 3.0 / 3.1 / 3.2 umbrella header |
| `oascpp/openapi/model.hpp` | OpenAPI 3.0 / 3.1 / 3.2 semantic AST (`Info`, `Operation`, `PathItem`, …) |
| `oascpp/openapi/document.hpp` | `openapi::Document` compiler (`SpecVersion`), lookups, validate & decode |
| `oascpp/schema/registry.hpp` | `SchemaRegistry`, `DocumentLoader` |
| `oascpp/schema/dialect.hpp` | dialect profiles and vocabulary bits |
| `oascpp/schema/compiled_schema.hpp` | compiled graph, resources, annotations |
| `oascpp/schema/compiler.hpp` | `CompileOptions`, `SchemaCompileSession` |
| `oascpp/schema/validator.hpp` | `ValidationOptions`, `AccessMode`, `Validator` |
| `oascpp/schema/inspect.hpp` | static type hints, member-schema lookup |
| `oascpp/schema/output.hpp` | annotations, `OutputFormat`, `EvaluationResult` |
| `oascpp/schema/std_regex.hpp` | opt-in `<regex>` matcher |
| `oascpp/schema/formats.hpp` | opt-in format checker |
| `oascpp/adapters/nlohmann_json.hpp` | optional `nlohmann/json` adapter |
| `oascpp/adapters/yaml_cpp.hpp` | optional `yaml-cpp` adapter |

## Conventions

- Types, templates and concepts: `PascalCase`
- Functions, member functions, variables, enumerators: `snake_case`
- Macros: `OASCPP_` prefix; file names: `snake_case`
- Namespaces: `oascpp`, implementation details in `oascpp::detail`
- No exceptions on validation hot paths: failures accumulate in `ValidationResult`
- Core headers stay free of `<iostream>`, `<sstream>`, `<regex>` and third-party
  dependencies; adapters are opt-in and self-detecting

## Roadmap

1. ~~Complete JSON Schema 2020-12 conformance using the official test suite~~
2. ~~Add OpenAPI 3.1 semantic model, YAML adapter, and full C++ Binding pipeline~~
3. Add HTTP path matching, parameter serialization, and request/response content negotiation
4. Add security requirements and external OpenAPI `$ref` loading

## License

Not chosen yet.
