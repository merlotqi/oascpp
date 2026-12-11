# oascpp

Static C++17 library with an early JSON Schema validation core for
OpenAPI-oriented applications. It does not yet validate complete OpenAPI
documents or request/response exchanges. Template-based bindings and optional
backend adapters remain header-based.

The goal is a library that validates the *document* and the *exchanges* an OpenAPI
description promises: request parameters and bodies, response payloads, content
negotiation. The JSON backend is an adapter concern, so the core never depends on
a specific parser.

## Status

Pre-alpha (library version 0.4.0). The JSON Schema 2020-12 engine passes the
official `draft2020-12` validation suite in full. Available today:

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
- `oascpp/adapters/nlohmann_json.hpp` — optional nlohmann/json adapter

Not implemented yet: the OpenAPI document model, path matching, parameter
serialization, request/response pipelines, and arbitrary-precision arithmetic.

### Schema engine notes

- One interpreter serves every dialect; `DialectProfile` is data, not a second
  compiler. 2020-12 and OpenAPI 3.1 are supported today, other dialects report
  `unsupported_dialect` instead of silently mis-validating.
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
  `OutputFormat::flag` skips annotation bookkeeping entirely unless the schema
  uses `unevaluated*`.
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
  `object_read_only_property`, and `AccessMode::response` rejects write-only ones
  with `object_write_only_property`. Access annotations roll back with a failed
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
- `examples/user_registration/` — validates registration requests against
  `components.schemas.RegistrationRequest` with `AccessMode::request`,
  `format_assertion` and the standard regex matcher, then decodes a valid
  instance into C++ structs with `oascpp::Bindings` and prints the stored
  record. Each file under `data/` is one case: `valid-*.json` must validate and
  decode, `invalid-<error_code>.json` must fail with that `ErrorCode`.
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
- optionally [nlohmann/json](https://github.com/nlohmann/json); without it the
  adapter header compiles to nothing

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

### Binding validated JSON to C++ types

Define the types in an application header. Register their fields in one
`.cpp` file and call the registration function at startup.

```cpp
// user_bindings.cpp
#include <oascpp/binding.hpp>
#include "user.hpp"

void register_user_bindings(oascpp::Bindings& bindings) {
  using oascpp::field;
  OASCPP_BIND(bindings, User::Address, field("postalCode", &User::Address::postcode));
  OASCPP_BIND(bindings, User, field("home", &User::home), field("addresses", &User::addresses));
}
```

Here `User` defines `Address home` and `std::vector<Address> addresses`, and
`User::Address` defines `std::string postcode`. Share the populated registry
with the code that calls `bindings.decode<User>(document.root())` after schema
validation. The decoder returns a `User` or diagnostics with JSON Pointer paths.
Vectors decode recursively. Optional members map missing fields and JSON null
to `std::nullopt`. Bound types must be default-constructible and their mapped
members writable.

## Layout

| Header | Purpose |
| --- | --- |
| `oascpp/value.hpp` | arena model, `ValueView` |
| `oascpp/document_builder.hpp` | `DocumentBuilder` |
| `oascpp/json_pointer.hpp` | pointer token escaping |
| `oascpp/error.hpp` | error codes, paths, results |
| `oascpp/result.hpp` | `Result<T>` |
| `oascpp/schema/registry.hpp` | `SchemaRegistry`, `DocumentLoader` |
| `oascpp/schema/dialect.hpp` | dialect profiles and vocabulary bits |
| `oascpp/schema/compiled_schema.hpp` | compiled graph, resources, annotations |
| `oascpp/schema/compiler.hpp` | `CompileOptions`, `SchemaCompileSession` |
| `oascpp/schema/validator.hpp` | `ValidationOptions`, `AccessMode`, `Validator` |
| `oascpp/schema/inspect.hpp` | static type hints, member-schema lookup |
| `oascpp/schema/output.hpp` | annotations, `OutputFormat`, `EvaluationResult` |
| `oascpp/schema/std_regex.hpp` | opt-in `<regex>` matcher |
| `oascpp/schema/formats.hpp` | opt-in format checker |
| `oascpp/adapters/*.hpp` | JSON backends |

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
2. Add OpenAPI dialect handling and document structural validation
3. Add path matching, parameter serialization, and request validation
4. Add response validation, content negotiation, and security requirements

## License

Not chosen yet.
