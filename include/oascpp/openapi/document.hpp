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
#include <oascpp/binding.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/model.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/compiler.hpp>
#include <oascpp/schema/registry.hpp>
#include <oascpp/schema/validator.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::openapi {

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
  [[nodiscard]] const Operation* find_operation(std::string_view method, std::string_view path_template) const noexcept;
  [[nodiscard]] const PathItem* find_path(std::string_view path_template) const noexcept;

  [[nodiscard]] const std::vector<Operation>& operations() const noexcept;
  [[nodiscard]] const std::vector<PathItem>& paths() const noexcept;

  // Target resolution failures are reported as diagnostics rather than Results:
  // route_not_found, request_body_missing, media_type_unsupported,
  // response_status_unmatched and schema_invalid. decode_* below turns the same
  // failures into DecodeResult diagnostics.
  /** @brief Validates @p instance against a named entry from components.schemas. */
  [[nodiscard]] ValidationResult validate_schema(std::string_view schema_name, ValueView instance,
                                                 schema::ValidationOptions options = {}) const;

  // Body validation locates the operation by id or by (method, path); access_mode
  // defaults to AccessMode::request when left at none.
  [[nodiscard]] ValidationResult validate_request_body(std::string_view operation_id, std::string_view media_type,
                                                       ValueView instance,
                                                       schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_request_body(std::string_view method, std::string_view path_template,
                                                       std::string_view media_type, ValueView instance,
                                                       schema::ValidationOptions options = {}) const;

  // Status is resolved as exact code, then "Nxx" range, then "default".
  // Response validation defaults access_mode to AccessMode::response.
  [[nodiscard]] ValidationResult validate_response_body(std::string_view operation_id, int status_code,
                                                        std::string_view media_type, ValueView instance,
                                                        schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_response_body(std::string_view method, std::string_view path_template,
                                                        int status_code, std::string_view media_type,
                                                        ValueView instance,
                                                        schema::ValidationOptions options = {}) const;

  // Streaming item validation uses MediaType::itemSchema instead of the whole-body schema.
  [[nodiscard]] ValidationResult validate_request_item(std::string_view operation_id, std::string_view media_type,
                                                       ValueView instance,
                                                       schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_request_item(std::string_view method, std::string_view path_template,
                                                       std::string_view media_type, ValueView instance,
                                                       schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_response_item(std::string_view operation_id, int status_code,
                                                        std::string_view media_type, ValueView instance,
                                                        schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_response_item(std::string_view method, std::string_view path_template,
                                                        int status_code, std::string_view media_type,
                                                        ValueView instance,
                                                        schema::ValidationOptions options = {}) const;

  // Decode helpers validate first, then decode: overloads taking Bindings use
  // runtime registration, the others use BindingTraits<T>. Failures, including
  // unresolved targets, are returned as DecodeResult diagnostics.
  //   decode_schema        - components.schemas entry
  //   decode_request_body  - MediaType::schema; access_mode defaults to request
  //   decode_response_body - MediaType::schema; access_mode defaults to response
  //   decode_request_item  - MediaType::itemSchema (3.2), never body schema
  //   decode_response_item - MediaType::itemSchema (3.2), never body schema
  template <class T>
  [[nodiscard]] DecodeResult<T> decode_schema(std::string_view schema_name, ValueView instance,
                                              const Bindings& bindings,
                                              schema::ValidationOptions validation_options = {},
                                              DecodeOptions decode_options = {}) const {
    return decode_with_target<T>(resolve_schema_target(schema_name), instance, bindings, std::move(validation_options),
                                 decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_schema(std::string_view schema_name, ValueView instance,
                                              schema::ValidationOptions validation_options = {},
                                              DecodeOptions decode_options = {}) const {
    return static_decode_with_target<T>(resolve_schema_target(schema_name), instance, std::move(validation_options),
                                        decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_body(std::string_view operation_id, std::string_view media_type,
                                                    ValueView instance, const Bindings& bindings,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return decode_with_target<T>(resolve_request_body_target(find_operation(operation_id), media_type), instance,
                                 bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_body(std::string_view operation_id, std::string_view media_type,
                                                    ValueView instance,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return static_decode_with_target<T>(resolve_request_body_target(find_operation(operation_id), media_type), instance,
                                        std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_body(std::string_view method, std::string_view path_template,
                                                    std::string_view media_type, ValueView instance,
                                                    const Bindings& bindings,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return decode_with_target<T>(resolve_request_body_target(find_operation(method, path_template), media_type),
                                 instance, bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_body(std::string_view method, std::string_view path_template,
                                                    std::string_view media_type, ValueView instance,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return static_decode_with_target<T>(resolve_request_body_target(find_operation(method, path_template), media_type),
                                        instance, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_body(std::string_view operation_id, int status_code,
                                                     std::string_view media_type, ValueView instance,
                                                     const Bindings& bindings,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return decode_with_target<T>(resolve_response_body_target(find_operation(operation_id), status_code, media_type),
                                 instance, bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_body(std::string_view operation_id, int status_code,
                                                     std::string_view media_type, ValueView instance,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return static_decode_with_target<T>(
        resolve_response_body_target(find_operation(operation_id), status_code, media_type), instance,
        std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_body(std::string_view method, std::string_view path_template,
                                                     int status_code, std::string_view media_type, ValueView instance,
                                                     const Bindings& bindings,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return decode_with_target<T>(
        resolve_response_body_target(find_operation(method, path_template), status_code, media_type), instance,
        bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_body(std::string_view method, std::string_view path_template,
                                                     int status_code, std::string_view media_type, ValueView instance,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return static_decode_with_target<T>(
        resolve_response_body_target(find_operation(method, path_template), status_code, media_type), instance,
        std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_item(std::string_view operation_id, std::string_view media_type,
                                                    ValueView instance, const Bindings& bindings,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return decode_with_target<T>(resolve_request_item_target(find_operation(operation_id), media_type), instance,
                                 bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_item(std::string_view operation_id, std::string_view media_type,
                                                    ValueView instance,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return static_decode_with_target<T>(resolve_request_item_target(find_operation(operation_id), media_type), instance,
                                        std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_item(std::string_view method, std::string_view path_template,
                                                    std::string_view media_type, ValueView instance,
                                                    const Bindings& bindings,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return decode_with_target<T>(resolve_request_item_target(find_operation(method, path_template), media_type),
                                 instance, bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_request_item(std::string_view method, std::string_view path_template,
                                                    std::string_view media_type, ValueView instance,
                                                    schema::ValidationOptions validation_options = {},
                                                    DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::request;
    }
    return static_decode_with_target<T>(resolve_request_item_target(find_operation(method, path_template), media_type),
                                        instance, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_item(std::string_view operation_id, int status_code,
                                                     std::string_view media_type, ValueView instance,
                                                     const Bindings& bindings,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return decode_with_target<T>(resolve_response_item_target(find_operation(operation_id), status_code, media_type),
                                 instance, bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_item(std::string_view operation_id, int status_code,
                                                     std::string_view media_type, ValueView instance,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return static_decode_with_target<T>(
        resolve_response_item_target(find_operation(operation_id), status_code, media_type), instance,
        std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_item(std::string_view method, std::string_view path_template,
                                                     int status_code, std::string_view media_type, ValueView instance,
                                                     const Bindings& bindings,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return decode_with_target<T>(
        resolve_response_item_target(find_operation(method, path_template), status_code, media_type), instance,
        bindings, std::move(validation_options), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_response_item(std::string_view method, std::string_view path_template,
                                                     int status_code, std::string_view media_type, ValueView instance,
                                                     schema::ValidationOptions validation_options = {},
                                                     DecodeOptions decode_options = {}) const {
    if (validation_options.access_mode == schema::AccessMode::none) {
      validation_options.access_mode = schema::AccessMode::response;
    }
    return static_decode_with_target<T>(
        resolve_response_item_target(find_operation(method, path_template), status_code, media_type), instance,
        std::move(validation_options), decode_options);
  }

 private:
  friend class detail::OpenApiCompiler;

  template <class T>
  [[nodiscard]] DecodeResult<T> decode_with_target(Result<schema::SchemaId> target, ValueView instance,
                                                   const Bindings& bindings,
                                                   schema::ValidationOptions validation_options,
                                                   DecodeOptions decode_options) const {
    if (!target) {
      ValidationResult vr;
      ValidationError err;
      err.code = target.error().code;
      err.message = target.error().message;
      vr.add_error(std::move(err));
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    ValidationResult vr = schema::validate(compiled_schemas_, target.value(), instance, std::move(validation_options));
    if (!vr.ok()) {
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    return bindings.decode<T>(instance, compiled_schemas_, target.value(), decode_options);
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> static_decode_with_target(Result<schema::SchemaId> target, ValueView instance,
                                                          schema::ValidationOptions validation_options,
                                                          DecodeOptions decode_options) const {
    if (!target) {
      ValidationResult vr;
      ValidationError err;
      err.code = target.error().code;
      err.message = target.error().message;
      vr.add_error(std::move(err));
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    ValidationResult vr = schema::validate(compiled_schemas_, target.value(), instance, std::move(validation_options));
    if (!vr.ok()) {
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    return oascpp::decode<T>(instance, compiled_schemas_, target.value(), decode_options);
  }

  [[nodiscard]] Result<schema::SchemaId> resolve_schema_target(std::string_view schema_name) const;
  [[nodiscard]] Result<schema::SchemaId> resolve_request_body_target(const Operation* op,
                                                                     std::string_view media_type) const;
  [[nodiscard]] Result<schema::SchemaId> resolve_response_body_target(const Operation* op, int status_code,
                                                                      std::string_view media_type) const;
  [[nodiscard]] Result<schema::SchemaId> resolve_request_item_target(const Operation* op,
                                                                     std::string_view media_type) const;
  [[nodiscard]] Result<schema::SchemaId> resolve_response_item_target(const Operation* op, int status_code,
                                                                      std::string_view media_type) const;

  std::shared_ptr<const ParsedDocument> root_document_;
  std::vector<std::shared_ptr<const ParsedDocument>> documents_;
  schema::CompiledSchema compiled_schemas_;
  SpecVersion spec_version_ = SpecVersion::openapi_3_1;
  std::string openapi_version_;
  Info info_;
  std::map<std::string, schema::SchemaId, std::less<>> component_schemas_;
  std::vector<Operation> operations_;
  std::vector<PathItem> paths_;
  std::map<std::string, std::size_t, std::less<>> operation_by_id_;
  std::map<std::string, std::size_t, std::less<>> path_by_template_;
};

}  // namespace oascpp::openapi
