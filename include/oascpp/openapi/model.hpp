/**
 * @file model.hpp
 * @brief Semantic AST for compiled OpenAPI 3.0 / 3.1 / 3.2 documents.
 *
 * Each struct mirrors an OpenAPI object rather than a JSON Schema node:
 * - Info -> Info Object
 * - MediaType -> Media Type Object
 * - Parameter -> Parameter Object
 * - RequestBody -> Request Body Object
 * - Response -> Response Object
 * - Operation -> Operation Object
 * - PathItem -> Path Item Object
 *
 * Schema-valued fields are SchemaId handles into the one compiled schema graph
 * owned by Document. Every struct also keeps a DocumentRef to its source node,
 * so fields this library does not model (examples, encoding, x- extensions,
 * security, links, callbacks) remain inspectable through Document::source_view().
 *
 * For objects reached through $ref, `source` points at the resolved target,
 * not at the occurrence of the reference. Some version-specific root fields
 * are validated but have no dedicated AST struct: jsonSchemaDialect and
 * components.pathItems, and 3.2 $self and components.mediaTypes. Read them
 * from the root source view when needed. Webhook operations are compiled into
 * operations() and can be looked up by operationId or by (method, webhook name),
 * but they are not routable request paths.
 */

#pragma once

#include <cstddef>
#include <oascpp/schema/compiled_schema.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp::openapi {

/** @brief Info Object; title and version are required by every OpenAPI version. */
struct Info {
  std::string title;
  /** @brief OpenAPI 3.1+ summary; absent in 3.0. */
  std::string summary;
  std::string description;
  /** @brief API version string, distinct from the `openapi` specification version. */
  std::string version;
  schema::DocumentRef source;
};

/**
 * @brief Media Type Object from an operation's `content` map.
 * @note `media_type` is the map key, not a field inside the object.
 */
struct MediaType {
  /** @brief MIME type key, e.g. "application/json"; parameters after ';' are ignored on lookup. */
  std::string media_type;
  /** @brief Whole-payload schema from the Media Type Object's `schema` field. */
  schema::SchemaId schema = schema::no_schema;
  /** @brief OpenAPI 3.2 `itemSchema`, used to validate one item of a streaming payload. */
  schema::SchemaId item_schema = schema::no_schema;
  schema::DocumentRef source;
};

/**
 * @brief Parameter Object.
 * @note (name, location) is the parameter identity, and operation-level entries
 *       override path-level entries with the same pair.
 */
struct Parameter {
  std::string name;
  /** @brief Value of `in`: query, header, path or cookie; 3.2 also allows querystring. */
  std::string location;
  bool required = false;
  bool deprecated = false;
  /** @brief Compiled `schema`, or the sole schema from a one-entry `content` map. */
  schema::SchemaId schema = schema::no_schema;
  schema::DocumentRef source;
};

/** @brief Request Body Object; `content` is keyed by media type. */
struct RequestBody {
  std::string description;
  /** @brief From `required`; false when omitted in the description. */
  bool required = false;
  std::vector<MediaType> content;
  schema::DocumentRef source;

  /** @brief Finds a media type by name; parameters after ';' and case are ignored. */
  [[nodiscard]] const MediaType* find_media_type(std::string_view media_type) const noexcept;
};

/**
 * @brief Response Object from the Responses Object map.
 * @note `status` is the map key: an exact code, an "Nxx" range or "default".
 */
struct Response {
  /** @brief Response key as written in the description, e.g. "200", "2XX" or "default". */
  std::string status;
  std::string description;
  std::vector<MediaType> content;
  schema::DocumentRef source;

  /** @brief Finds a media type by name; parameters after ';' and case are ignored. */
  [[nodiscard]] const MediaType* find_media_type(std::string_view media_type) const noexcept;
};

/**
 * @brief Operation Object.
 * @note `method` and `path_template` come from the containing Path Item; OpenAPI
 *       does not repeat them inside the operation itself.
 */
struct Operation {
  /** @brief HTTP method name, including 3.2 `query` and custom additionalOperations keys. */
  std::string method;
  /** @brief Path Item key, including template parameters such as "/pets/{petId}". */
  std::string path_template;
  /** @brief Unique `operationId` used by find_operation(); empty when not declared. */
  std::string operation_id;
  std::string summary;
  std::string description;
  bool deprecated = false;
  /** @brief Path-level parameters merged with operation-level overrides. */
  std::vector<Parameter> parameters;
  std::optional<RequestBody> request_body;
  /** @brief Responses keyed by status code/range/default. */
  std::vector<Response> responses;
  schema::DocumentRef source;

  /**
   * @brief Resolves a status code to a response.
   * @note Exact match, then "Nxx" range, then "default"; nullptr when none match.
   */
  [[nodiscard]] const Response* find_response(int status_code) const noexcept;
};

/**
 * @brief Path Item Object.
 * @note `operation_indices` point into Document::operations(); the operations are
 *       stored in a flat vector so lookups by id and by method+path share them.
 */
struct PathItem {
  /** @brief Path template key from `paths`, always starting with '/'. */
  std::string path_template;
  std::string summary;
  std::string description;
  std::vector<std::size_t> operation_indices;
  schema::DocumentRef source;
};

}  // namespace oascpp::openapi
