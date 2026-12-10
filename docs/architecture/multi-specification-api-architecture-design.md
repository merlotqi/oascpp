# Multi-Specification API Architecture Design

**Date:** 2026-12-10  
**Status:** ~~Proposed~~ **DEPRECATED (2026-12-11)**  
**Target:** Post-0.3.0 architecture foundation

> [!CAUTION]
> **This document is deprecated and must not be used to plan or implement work.**
> It is retained unmodified for historical reference only. It was found to omit
> prerequisites in the schema subsystem (multi-entry compilation, per-resource
> dialects, discovery inside non-schema documents, type introspection) and to
> order phases incorrectly.
>
> Superseded by:
> [`docs/superpowers/specs/2026-12-11-schema-foundations-for-api-backends-design.md`](../superpowers/specs/2026-12-11-schema-foundations-for-api-backends-design.md)

---

## 1. Context

oascpp currently provides a parser-independent JSON arena, a JSON Schema 2020-12
compiler and validator, an OpenAPI 3.1 schema dialect, annotation output, optional
regex and format helpers, and an optional nlohmann/json adapter.

The architectural question is broader than JSON Schema validation:

> Can the same library eventually compile and validate JSON Schema documents,
> OpenAPI documents, Swagger 2.0 documents, and HTTP exchanges without creating
> one monolithic, version-specific compiler?

Yes. The project must separate document representation, reference resolution,
semantic compilation, and runtime exchange processing. These layers can share
infrastructure while keeping specification semantics independent.

JSON Schema nodes must not become the storage location for OpenAPI paths,
parameters, responses, security schemes, callbacks, or vendor extensions.

### 1.1 Current baseline

The following components are suitable for long-term reuse:

- ParsedDocument and ValueView provide an immutable, parser-independent JSON arena.
- DocumentBuilder provides a stable target for JSON and future YAML adapters.
- SchemaCompiler and CompiledSchema provide a compact compiled schema graph with
  multi-document resources, IDs, anchors, and dynamic references.
- Schema owns source documents and the compiled graph together.
- ValidationResult, ErrorPath, and Result provide a general result foundation.
- PatternMatcher, FormatChecker, and DocumentLoader demonstrate injectable
  dependencies without forcing I/O or third-party libraries into the core.
- The compiled schema graph is immutable and validation state is per-run, which
  supports concurrent validation.

The following areas need structural work:

- SchemaRegistry and reference resolution currently use JSON Schema terminology
  and assumptions.
- CompiledSchema and SchemaNode are intentionally schema-specific.
- There is no compiled OpenAPI document model.
- There is no normalized API model for routes, operations, parameters, bodies,
  responses, or security requirements.
- There is no transport-neutral HTTP request or response model.
- ValidationError cannot directly represent operation, parameter, media type,
  status code, or source-document context.
- Bindings maps decoded JSON values to C++ objects; it is not a wire codec.
- The build produces one static target, which will become costly as the API
  runtime grows.

### 1.2 Goals

1. Support multiple JSON-like specification families through explicit semantic
   backends.
2. Preserve compatibility with the existing JSON Schema API and behavior.
3. Maintain JSON Schema 2020-12 and OpenAPI 3.1 schema dialect support.
4. Add a compiled OpenAPI document model, beginning with OpenAPI 3.1.
5. Define a normalized API IR consumed by shared routing and exchange validation.
6. Add a transport-neutral request and response model.
7. Allow OpenAPI 3.0, later OpenAPI 3.x profiles, and Swagger 2.0 to lower into
   the same runtime model while preserving source-specific semantics.
8. Keep document loading and network I/O outside the core.
9. Keep validation deterministic and suitable for concurrent use.
10. Provide an incremental migration path for existing schema users.

### 1.3 Non-goals

This design does not include:

- Acting as an HTTP server, proxy, or network client.
- Fetching OAuth metadata or validating remote tokens.
- Generating servers, clients, SDKs, or documentation UI.
- Automatically executing Callback or Link operations.
- Bundling every JSON, YAML, XML, or media codec into the core library.
- Arbitrary-precision JSON numbers in the first implementation phase.
- Automatic support for every historical specification version.

Callbacks, links, and security schemes will be compiled and matched against
caller-provided data. Network behavior remains the responsibility of the host
application.

---

## 2. Compatibility Model

Compatibility has two independent axes.

### 2.1 Representation compatibility

The representation layer accepts JSON-like documents:

- JSON through a parser adapter.
- YAML through a future adapter that builds a ParsedDocument.
- Direct construction through DocumentBuilder for tests and generated input.

File extensions and top-level directory names have no semantic meaning.

### 2.2 Semantic compatibility

The semantic layer interprets a document according to an explicit profile:

- JSON Schema dialect.
- OpenAPI version.
- Swagger 2.0.
- A future API specification backend.

A file named schema.json is therefore not a specification type. Its behavior is
selected from its content or from an explicit compile option.

### 2.3 Detection precedence

The multi-spec compiler should use this order:

1. Explicit profile supplied by the caller.
2. Recognized top-level marker such as openapi or swagger.
3. Recognized $schema URI for schema-only documents.
4. A compatibility default only where an existing API requires one.
5. Otherwise, an ambiguous-profile diagnostic.

Existing schema::Schema::compile may retain its JSON Schema 2020-12 default for
backward compatibility. The broader multi-spec entry point should not silently
guess when the document is ambiguous.

### 2.4 Initial support matrix

| Input family | Current state | Target state |
| --- | --- | --- |
| JSON Schema 2020-12 | Supported | Maintain required conformance |
| OpenAPI 3.1 schema dialect | Supported | Reuse in the OpenAPI compiler |
| Custom 2020-12 meta-schema | Partially supported | Preserve and expand vocabulary handling |
| JSON Schema 2019-09 | Recognized, unsupported | Add a dialect backend and conformance tests |
| JSON Schema draft 7 | Recognized, unsupported | Add a dialect backend and conformance tests |
| JSON Schema draft 4 | Not implemented | Add only with draft-specific tests |
| OpenAPI 3.1 document | Not implemented | First complete API document target |
| OpenAPI 3.0 document | Placeholder profile only | Compile through an OpenAPI 3.x backend |
| Later stable OpenAPI 3.x profiles | Not implemented | Add versioned profiles and fixtures |
| Swagger 2.0 document | Not implemented | Separate backend lowering to the API IR |
| YAML input | Adapter concern | Optional YAML adapter |

OpenAPI 3.0, 3.1, and later 3.x versions must be tested independently. They are
not aliases for one another.

---

## 3. Architectural Principles

### 3.1 Shared infrastructure, separate semantic compilers

All specifications may share:

- Document storage.
- URI normalization.
- External document loading.
- JSON Pointer resolution.
- Source provenance.
- Compile and runtime diagnostics.
- Memory and allocation conventions.

Each specification owns its semantic model and compile rules.

### 3.2 Normalize at the API level

OpenAPI and Swagger 2.0 may lower into a normalized API IR for routing and
exchange validation. JSON Schema remains a separate compiled subsystem referenced
by that IR.

Normalization must preserve distinctions required for correct evaluation and
diagnostics.

### 3.3 Keep schema nodes schema-specific

SchemaNode remains the representation of a JSON Schema node. It must not gain
fields for paths, methods, parameters, bodies, responses, security schemes,
callbacks, or links.

### 3.4 Resolve references by context

Reference targets are interpreted according to their source context:

- A Schema Object reference expects a Schema resource.
- A parameter reference expects a Parameter Object.
- A response reference expects a Response Object.
- A Swagger reusable-object reference expects a Swagger-specific object.

The generic resolver records the URI and target location. The calling compiler
validates the expected object kind.

### 3.5 Compile once, validate many times

Compiled API and schema graphs are immutable after construction. Mutable state
belongs to a per-call run object.

### 3.6 Keep I/O replaceable

The core performs no network or filesystem I/O. It accepts DocumentLoader,
MediaCodec, caller-provided HTTP views, and caller-provided security evidence.

### 3.7 Preserve provenance

Every compiled API object retains:

- Source document URI.
- Arena node index.
- Materialized JSON Pointer where required.
- Declared specification profile.

Source provenance is required for diagnostics, extension handling, and tooling.

---

## 4. Target Architecture

~~~text
+-------------------+       +-------------------+
| JSON Adapter      |       | Optional YAML     |
| nlohmann/json ... |       | Adapter           |
+---------+---------+       +---------+---------+
          \                         /
           v                       v
          +-----------------------------+
          | DocumentStore               |
          | URI -> ParsedDocument       |
          +--------------+--------------+
                         |
                         v
          +-----------------------------+
          | ResourceResolver            |
          | URI + pointer + expected kind
          +------+---------------+------+
                 |               |
       +---------v----+   +------v----------------+
       | Schema Compiler |   | Spec Compilers        |
       | 2019-09/2020-12 |   | OpenAPI, Swagger 2.0 |
       +---------+-------+   +------+----------------+
                 |                  |
                 v                  v
          +-------------+  +------------------------+
          | Compiled    |  | Normalized Compiled API|
          | Schema      |  | IR                     |
          +------+------+  +-----------+------------+
                 \                    /
                  \                  /
                   v                v
          +-----------------------------+
          | API Runtime                 |
          | route, params, body,        |
          | responses, security         |
          +--------------+--------------+
                         |
             +-----------+-----------+
             |                       |
             v                       v
      +-------------+          +-------------+
      | RequestView |          | ResponseView|
      +------+------+          +------+------+
             \                       /
              +----------+-----------+
                         |
                         v
                +--------------------+
                | Typed Diagnostics  |
                +--------------------+
~~~

The dependency direction is:

1. Core depends on no parser.
2. Schema and API compilers depend on core and the resource layer.
3. API compilers may depend on the schema subsystem.
4. Runtime depends on compiled graphs and codec interfaces.
5. Adapters depend on core or runtime interfaces, never the reverse.

---

## 5. Detailed Design

### 5.1 Generic document store

SchemaRegistry should be generalized without changing its current public
behavior.

~~~cpp
class DocumentStore {
 public:
  Result<void> add(
      std::string_view uri,
      std::shared_ptr<const ParsedDocument> document);

  std::shared_ptr<const ParsedDocument> find(
      std::string_view canonical_uri) const;
};
~~~

SchemaRegistry may become a compatibility wrapper or type alias. The store owns
document identity and lifetime but does not decide whether a target is a Schema,
Parameter, Response, or another semantic object.

### 5.2 Generic reference resolver

The resolver combines:

- RFC 3986 URI resolution.
- Canonical URI handling.
- JSON Pointer decoding.
- Registry and loader lookup.
- Source provenance.

Illustrative target:

~~~cpp
enum class ReferenceKind : std::uint8_t {
  any,
  schema,
  path_item,
  operation,
  parameter,
  request_body,
  response,
  security_scheme,
  callback,
  link,
};

struct ResolvedReference {
  std::string canonical_uri;
  DocumentRef target;
  ReferenceKind expected_kind = ReferenceKind::any;
};

class ResourceResolver {
 public:
  Result<ResolvedReference> resolve(
      std::string_view reference,
      std::string_view base_uri,
      ReferenceKind expected_kind);
};
~~~

The exact C++ shape may change. Reference location and object-kind validation
must remain separate steps.

Each compiler remains responsible for:

- Determining which properties create a reference context.
- Detecting legal and illegal cycles.
- Applying version-specific sibling semantics.
- Recording source provenance.

### 5.3 JSON Schema subsystem

The schema subsystem continues to own:

- JSON Schema dialects.
- $ref, $dynamicRef, $id, $anchor, and vocabulary behavior.
- Schema node compilation.
- Instance validation.
- Annotation and Standard Output formats.

API compilers must not duplicate JSON Schema validation. They reference compiled
schemas by stable handles.

Older JSON Schema dialects require explicit semantic profiles and official
conformance tests. Feature flags alone are insufficient when parsing or
evaluation grammar differs.

### 5.4 Specification profiles

schema::DialectProfile is appropriate for schema dialects. The wider API
compiler needs a separate profile.

~~~cpp
enum class ApiSpecKind : std::uint8_t {
  openapi,
  swagger,
  asyncapi,
};

struct ApiSpecProfile {
  ApiSpecKind kind;
  std::uint16_t major;
  std::uint16_t minor;
  std::uint16_t patch;
  std::uint64_t capabilities;
};
~~~

The profile controls:

- Reference Object semantics.
- Schema dialect.
- Parameter serialization defaults.
- Request body representation.
- Media type declarations.
- Response key rules.
- Security scheme forms.
- Callback and webhook support.
- Extension preservation.

### 5.5 Normalized API IR

The normalized IR is the runtime contract shared by OpenAPI and Swagger 2.0. It
should use integer handles and contiguous pools rather than separately allocated
object graphs.

Illustrative conceptual types:

~~~cpp
struct CompiledApi {
  ApiSpecProfile source_profile;
  ValueHandle documentation;
  SchemaId documentation_schema;
  Run servers;
  Run paths;
  Run webhooks;
  Run security_schemes;
  Run extensions;
};

struct CompiledOperation {
  HttpMethod method;
  SourceRef source;
  StringHandle operation_id;
  std::uint8_t flags;
  Run parameters;
  OptionalRequestBody request_body;
  Run responses;
  Run security_alternatives;
  Run callbacks;
  Run links;
  Run extensions;
};

struct CompiledParameter {
  ParameterLocation location;
  ParameterStyle style;
  bool explode;
  bool allow_reserved;
  bool required;
  SourceRef source;
  StringHandle name;
  SchemaId schema;
  MediaTypeId content;
  Run extensions;
};

struct CompiledRequestBody {
  bool required;
  SourceRef source;
  Run media_variants;
  Run extensions;
};

struct CompiledResponse {
  StatusSelector selector;
  SourceRef source;
  Run headers;
  Run media_variants;
  Run links;
  Run extensions;
};
~~~

Every object retains a source reference. Every schema-bearing object points to
compiled schema handles. Vendor extensions remain accessible as raw ValueView
values. Runtime code does not parse top-level specification property names on
each request.

### 5.6 Backend compilers

#### OpenAPI compiler

The first backend targets OpenAPI 3.1 and compiles:

- Info and external documentation.
- Servers and variables.
- Paths and path items.
- Operations.
- Path-level and operation-level parameters.
- Request bodies.
- Responses, headers, media types, and encodings.
- Components and references.
- Security schemes and requirement alternatives.
- Tags, callbacks, links, examples, and extensions.

OpenAPI 3.0 and later 3.x versions may share infrastructure where behavior
matches and use profile branches where behavior differs.

#### Swagger 2.0 compiler

Swagger 2.0 requires a distinct backend. Important differences include:

- Document-level host, basePath, schemes, consumes, and produces.
- Body parameters instead of OpenAPI 3 Request Body Objects.
- Swagger-specific reusable parameters, responses, and security definitions.
- Schema Object rules derived from an older draft.
- Different reference sibling behavior.

The Swagger compiler lowers successful results into the normalized API IR. It
must not reinterpret a Swagger document as OpenAPI 3.x.

#### Future backends

AsyncAPI or another JSON/YAML specification can add a compiler when its objects
can produce normalized operations or when it requires a dedicated runtime model.
The core document and resource layers remain reusable.

### 5.7 Route compilation

Path matching is compiled rather than performed by scanning source documents.

The route compiler supports:

- Literal path segments.
- Templated segments.
- An explicit trailing-slash policy.
- Path parameter decoding.
- Path parameter capture with uniqueness checks.
- Literal precedence over templated segments.
- Ambiguous-template detection.
- Server prefix and variable expansion.
- Path Item and Operation references.
- Webhook and callback indexes.

Illustrative result:

~~~cpp
struct RouteMatch {
  OperationId operation;
  PathParameterView path_parameters;
  bool path_decoded;
};
~~~

Route dispatch must avoid per-request document lookup or a linear scan of all
paths.

### 5.8 Runtime input model

The runtime uses a transport-neutral HTTP view.

~~~cpp
struct HeaderField {
  std::string_view name;
  std::string_view raw_value;
};

struct HttpRequestView {
  std::string_view method;
  std::string_view raw_path;
  std::string_view raw_query;
  HeaderRange headers;
  ByteRange body;
};

struct HttpResponseView {
  int status;
  HeaderRange headers;
  ByteRange body;
};
~~~

The host application owns underlying buffers for the duration of validation.

The runtime pipeline has explicit stages:

1. Select an operation.
2. Decode path and query data.
3. Decode headers and cookies.
4. Normalize request parameters.
5. Select a request media type and codec.
6. Validate request parameters and body.
7. Evaluate security evidence.
8. Select a response by status.
9. Decode response headers and body.
10. Validate response content and emit diagnostics.

Each stage should be callable independently.

### 5.9 Parameter serialization

Parameter handling follows the source profile and parameter metadata.

Required capabilities include:

- Path, query, header, and cookie locations.
- simple, label, matrix, form, spaceDelimited, pipeDelimited, and deepObject
  styles where supported.
- explode behavior.
- allowReserved where supported.
- Primitive, array, and object values.
- Repeated headers.
- Percent-decoding at the correct stage.
- Missing values distinguished from empty strings.
- Content-based parameters with explicit codecs.

Decoded parameter values should be built in an arena and passed directly to
CompiledSchema.

### 5.10 Media codecs and bodies

Body parsing belongs to a codec layer.

~~~cpp
class MediaCodec {
 public:
  virtual ~MediaCodec() = default;

  virtual bool supports(std::string_view media_type) const = 0;

  virtual Result<DecodedBody> decode(
      std::string_view media_type,
      ByteRange body,
      const DecodeLimits& limits) = 0;
};
~~~

DecodedBody must make ownership explicit when it contains a ValueView. A
codec-created ParsedDocument remains alive through validation and application
decoding.

Initial codecs may include JSON, text, form URL encoding, multipart, and binary
pass-through. XML and other formats remain optional adapters because a schema
library cannot infer an arbitrary XML-to-JSON mapping.

### 5.11 Security requirements

Security Requirement Objects express alternatives containing required schemes
and scopes. The runtime receives authentication evidence from the host.

Illustrative input:

~~~cpp
struct SecurityEvidence {
  Run authenticated_schemes;
  Run granted_scopes;
};
~~~

The core does not fetch OAuth metadata, perform remote token validation, or
contact identity providers.

### 5.12 Diagnostics

Schema and API diagnostics share result mechanics but retain distinct context.

~~~cpp
enum class DiagnosticPhase : std::uint8_t {
  document,
  reference,
  schema,
  route,
  parameter,
  request_body,
  response,
  security,
  callback,
  link,
};

struct SourceRef {
  std::string document_uri;
  std::uint32_t node_index;
};

struct ApiDiagnostic {
  ErrorCode code;
  DiagnosticPhase phase;
  SourceRef source;
  OperationId operation;
  std::string parameter_name;
  std::string media_type;
  int status = 0;
  ValidationResult schema_errors;
  std::string message;
};
~~~

ValidationError remains the JSON Schema instance/schema diagnostic. API failures
may contain zero or more schema errors. Stable codes and source locations are the
machine-readable surface; messages remain informational.

### 5.13 Vendor extensions and metadata

OpenAPI and Swagger documents commonly contain x- extensions that applications
need.

Extensions remain as zero-copy ValueView or DocumentRef handles with source
provenance. Schema annotations remain in the schema subsystem. API metadata such
as summary, description, deprecated, externalDocs, and examples remains in the
compiled API model.

---

## 6. Public API and Build Boundaries

### 6.1 Proposed headers

~~~text
include/oascpp/spec/document_store.hpp
include/oascpp/spec/reference_resolver.hpp
include/oascpp/spec/profile.hpp
include/oascpp/openapi/compiler.hpp
include/oascpp/openapi/compiled_api.hpp
include/oascpp/openapi/runtime.hpp
include/oascpp/openapi/diagnostics.hpp
include/oascpp/swagger2/compiler.hpp
include/oascpp/http/request.hpp
include/oascpp/http/response.hpp
include/oascpp/http/media_codec.hpp
~~~

These paths are illustrative. OpenAPI and HTTP concepts must remain outside the
schema namespace.

### 6.2 Build targets

The current target should evolve into:

- oascpp::core: Value model, JSON Pointer, errors, and results.
- oascpp::schema: JSON Schema compiler and validator.
- oascpp::openapi: OpenAPI compiler, API IR, and runtime.
- oascpp::swagger2: Swagger 2.0 compiler.
- oascpp::oascpp: aggregate compatibility target.

Optional JSON, YAML, XML, and media adapters remain separate targets or
header-only components.

### 6.3 Compatibility

The following APIs remain valid during migration:

- schema::Schema::compile.
- schema::CompileOptions.
- SchemaRegistry.
- CompiledSchema.
- Validator.
- Bindings.

The generic resource layer can be introduced beneath these APIs before OpenAPI
compilation becomes public. Low-level compiled representations should eventually
move behind stable facades.

### 6.4 C++ standard

C++17 remains sufficient. The design does not require reflection or exceptions
on validation hot paths.

---

## 7. Implementation Phases

### Phase 0: Generic resource foundation

- Add DocumentStore.
- Add a generic resolver seam using the existing RFC 3986 utilities.
- Add expected reference-kind metadata.
- Keep SchemaRegistry as a compatibility wrapper.
- Prove current schema behavior is unchanged.

No user-visible OpenAPI feature is added in this phase.

### Phase 1: OpenAPI 3.1 document compiler

- Add profile detection.
- Compile the OpenAPI object model and source provenance.
- Resolve context-sensitive references.
- Validate structural and semantic document rules.
- Add official fixtures and negative semantic tests.

### Phase 2: Routing and parameters

- Add the compiled route index.
- Add operation selection and path capture.
- Decode path, query, header, and cookie values.
- Support parameter styles and schema validation.
- Detect path and parameter conflicts.

### Phase 3: Request and response exchanges

- Add request and response views.
- Add JSON, text, form, multipart, and binary codec boundaries.
- Validate request bodies.
- Validate response status, headers, media types, and bodies.
- Add content negotiation helpers.

### Phase 4: Security and API relationships

- Compile security schemes and requirements.
- Evaluate caller-provided security evidence.
- Compile callback and webhook indexes.
- Compile link descriptors and correlation metadata.

### Phase 5: Swagger 2.0 backend

- Add the Swagger profile and compiler.
- Compile Swagger Schema Objects.
- Normalize body, query, header, and path parameters.
- Normalize consumes and produces.
- Lower into the shared runtime model.

### Phase 6: Additional dialects and adapters

Implement independently:

- JSON Schema 2019-09.
- JSON Schema draft 7.
- JSON Schema draft 4.
- Optional YAML frontend.
- Optional XML or other codecs.

Each schema dialect requires an official conformance runner.

---

## 8. Testing Strategy

### 8.1 Schema compatibility

- Keep required JSON Schema 2020-12 conformance at 100 percent.
- Keep optional skips explicit and documented.
- Add full conformance suites for each additional dialect.

### 8.2 Specification fixtures

- Compile representative valid OpenAPI and Swagger documents.
- Test every version-specific behavior separately.
- Include invalid fixtures for shape, uniqueness, required relationships,
  reference kind, path parameter coverage, and security requirements.
- Verify source locations in representative diagnostics.

### 8.3 Route and parameter tests

- Literal versus templated priority.
- Ambiguous route detection.
- Server prefixes and variables.
- Every supported style and explode combination.
- Missing versus empty values.
- Percent encoding and reserved characters.
- Repeated headers.
- Deep objects and arrays.

### 8.4 Exchange tests

- Media type matching with parameters.
- JSON body success and failure.
- Form and multipart bodies.
- Exact response code, range, and default selection.
- Header schema validation.
- Security alternatives and scope combinations.
- Codec lifetime and decoding limits.

### 8.5 Robustness

- Cyclic references.
- Configurable depth and node limits.
- Concurrent validation with one immutable compiled API.
- Deterministic errors across runs.
- Fuzzing for URI resolution, routing, parameter decoding, and parsers.
- Sanitizer builds.

---

## 9. Acceptance Criteria

The multi-spec foundation is complete when:

1. Existing JSON Schema unit and conformance tests continue to pass.
2. SchemaRegistry callers can use the generic store through a compatibility
   wrapper.
3. OpenAPI and Swagger can use different reference semantics without modifying
   schema validation internals.
4. A valid OpenAPI document compiles into immutable normalized API structures
   with source provenance.
5. A request can be routed, decoded, and validated without consulting raw
   specification objects.
6. A response can be selected and validated from the compiled API.
7. Security evidence can be evaluated without core network access.
8. Swagger 2.0 can lower into the runtime model without pretending to be
   OpenAPI 3.x.
9. Unsupported profiles and capabilities fail explicitly.
10. No new mandatory third-party dependency is introduced into the core.
11. The C++17 build remains warning-clean.
12. Parsers and codecs remain adapters or caller-supplied implementations.

---

## 10. Risks and Open Decisions

### 10.1 Version scope

OpenAPI 3.1 is the first document target because it aligns with JSON Schema
2020-12. The exact 3.0 and later 3.x support matrix must be fixed before
implementation starts.

### 10.2 Normalization fidelity

Over-normalization can hide source differences. Every normalized field must
preserve required behavior or carry enough profile and source metadata to
reconstruct it.

### 10.3 XML mapping

OpenAPI XML metadata does not define a universal XML-to-JSON transformation. XML
validation remains codec-driven.

### 10.4 Duplicate keys and malformed JSON

The arena can preserve duplicate members while adapters may reject or normalize
them. Duplicate-key policy and source-location reporting must be an explicit
adapter contract.

### 10.5 Public compiled representation

Exposing every graph field makes version support harder. Stable high-level
facades should be established before broad adoption.

### 10.6 File-name inference

The compiler never infers semantics from names such as schema.json,
openapi.json, or swagger.yaml. Content markers and explicit profiles are
authoritative.

---

## 11. Recommended First Change

Do not begin by adding OpenAPI fields to SchemaNode.

The first implementation change should be the generic resource foundation:

1. Extract URI and JSON Pointer resolution from schema-only ownership.
2. Introduce expected reference kinds.
3. Implement SchemaRegistry on top of the generic store.
4. Refactor the schema compiler to use the resolver while preserving behavior.
5. Add regression and concurrency tests.

This is the narrowest structural change that enables later specification
backends while leaving the JSON Schema engine stable.
