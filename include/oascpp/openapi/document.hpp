/**
 * @file document.hpp
 * @brief Compiled OpenAPI 3.0 / 3.1 / 3.2 document and its validation/decode API.
 *
 * The compiler lowers the description into the AST in model.hpp and compiles
 * every schema-valued field into one shared schema graph:
 * - components.schemas and inline parameter/schema/content/itemSchema fields;
 * - dialect openapi30 for 3.0, openapi31 for 3.1/3.2, optionally overridden by
 *   the description's jsonSchemaDialect;
 * - external references resolved through the registry / DocumentLoader seam.
 *
 * Lookups work by component name, operationId, or method+path. Body validation
 * uses a Media Type Object's `schema`; streaming item validation uses 3.2
 * `itemSchema` and never falls back to the whole-body schema.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <oascpp/binding/types.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/error.hpp>
#include <oascpp/openapi/model.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/compiler.hpp>
#include <oascpp/schema/registry.hpp>
#include <oascpp/schema/validator.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp::openapi {

class Target;
class OperationView;

namespace detail {
class OpenApiCompiler;
}  // namespace detail

/** @brief OpenAPI specification family detected from the `openapi` field prefix. */
enum class SpecVersion : std::uint8_t {
  openapi_3_0 = 0,
  openapi_3_1 = 1,
  openapi_3_2 = 2,
};

/**
 * @brief Options for compiling an OpenAPI description into the AST and schema graph.
 * @note base_uri is the document base for resolving $refs; in 3.2 a root $self
 *       URI is resolved against it and takes precedence for relative references.
 */
struct CompileOptions {
  const schema::SchemaRegistry* registry = nullptr;
  schema::DocumentLoader document_loader;
  std::string base_uri;
  std::vector<schema::ExtensionVocabulary> extension_vocabularies;
  std::size_t max_schemas = std::size_t{1} << 20;
  std::size_t max_documents = 1024;
  std::size_t max_depth = 256;
  schema::ValidationOptions validation_options;
  DecodeOptions decode_options;
};

/**
 * @brief Immutable compiled OpenAPI AST plus its schema graph.
 * @note Owns the root document, every document loaded through the registry/loader
 *       and the compiled schema graph; callers may release their own shared_ptrs.
 *       Pointers and views returned by lookups borrow from this Document and are
 *       valid only while it is alive. A const Document can be shared across threads.
 */
class Document {
 public:
  Document() = default;

  /**
   * @brief Compiles @p document into a semantic model plus one shared schema graph.
   * @param document OpenAPI description to take ownership of.
   * @param options Registry, loader, base URI and limits for external references.
   * @return Compiled document, or an error such as unsupported_dialect.
   * @note Documents fetched through options are retained by the result, so no
   *       external lifetime management is required after a successful compile.
   */
  [[nodiscard]] static Result<Document> compile(ParsedDocument document, CompileOptions options = {});

  [[nodiscard]] bool valid() const noexcept;
  [[nodiscard]] SpecVersion spec_version() const noexcept;
  [[nodiscard]] std::string_view openapi_version() const noexcept;
  [[nodiscard]] const Info& info() const noexcept;
  [[nodiscard]] const schema::CompiledSchema& schemas() const noexcept;
  /**
   * @brief Returns the description node for an AST object's DocumentRef.
   * @note For objects reached through $ref this is the resolved target node.
   *       Use it to read x- extensions and fields not promoted into the AST.
   */
  [[nodiscard]] ValueView source_view(schema::DocumentRef ref) const noexcept;

  // Lookups return no_schema or nullptr when the name, operation or path is
  // absent. Returned pointers borrow from this Document.
  [[nodiscard]] schema::SchemaId find_schema(std::string_view name) const noexcept;
  [[nodiscard]] const Operation* find_operation(std::string_view operation_id) const noexcept;
  /** @brief Looks up an operation by its exact path template. */
  [[nodiscard]] const Operation* find_operation(std::string_view method, std::string_view path_template) const noexcept;
  /**
   * @brief Looks up an operation for a concrete request path.
   * @note A concrete path takes precedence over templates. A template segment
   *       such as `{petId}` matches exactly one non-empty path segment. Query
   *       strings and fragments are ignored for routing.
   */
  [[nodiscard]] const Operation* find_operation_by_path(std::string_view method,
                                                        std::string_view request_path) const noexcept;
  [[nodiscard]] const PathItem* find_path(std::string_view path_template) const noexcept;

  [[nodiscard]] const std::vector<Operation>& operations() const noexcept;
  [[nodiscard]] const std::vector<PathItem>& paths() const noexcept;

  /**
   * @brief Returns preconfigured default ValidationOptions for @p default_access.
   * @note Returned by const reference so Target::validate() / Target::decode()
   *       incur zero ValidationOptions copies on the default hot path.
   */
  [[nodiscard]] const schema::ValidationOptions& default_validation_options(
      schema::AccessMode default_access = schema::AccessMode::none) const noexcept;
  [[nodiscard]] const DecodeOptions& default_decode_options() const noexcept;

  /** @brief Resolves a named component schema into a reusable Target handle. */
  [[nodiscard]] Result<Target> schema_target(std::string_view schema_name) const;
  /** @brief Resolves an operation by operationId into an OperationView handle. */
  [[nodiscard]] Result<OperationView> operation(std::string_view operation_id) const;
  /** @brief Resolves an operation by HTTP method and path template into an OperationView handle. */
  [[nodiscard]] Result<OperationView> operation(std::string_view method, std::string_view path_template) const;
  /** @brief Resolves an operation by HTTP method and concrete request path. */
  [[nodiscard]] Result<OperationView> operation_by_path(std::string_view method, std::string_view request_path) const;

 private:
  friend class detail::OpenApiCompiler;

  std::shared_ptr<const ParsedDocument> root_document_;
  std::vector<std::shared_ptr<const ParsedDocument>> documents_;
  schema::CompiledSchema compiled_schemas_;
  SpecVersion spec_version_ = SpecVersion::openapi_3_1;
  std::string openapi_version_;
  Info info_;
  std::map<std::string, schema::SchemaId, std::less<>> component_schemas_;
  std::vector<Operation> operations_;
  std::vector<PathItem> paths_;
  // Webhook Path Items (OpenAPI 3.1+): their operations are discoverable by
  // operationId or by (method, webhook name) but are not routable request paths.
  std::vector<PathItem> webhooks_;
  std::map<std::string, std::size_t, std::less<>> operation_by_id_;
  std::map<std::string, std::size_t, std::less<>> path_by_template_;
  std::map<std::string, std::size_t, std::less<>> webhook_by_name_;
  schema::ValidationOptions validation_none_;
  schema::ValidationOptions validation_request_;
  schema::ValidationOptions validation_response_;
  DecodeOptions default_decode_options_;
};

}  // namespace oascpp::openapi

#include <oascpp/openapi/target.hpp>
