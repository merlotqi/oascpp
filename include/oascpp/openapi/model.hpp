#pragma once

// Semantic model for compiled OpenAPI 3.1 documents. Every struct keeps a
// DocumentRef back to its source node in the parsed document so callers can
// inspect extension fields or metadata without copying the JSON tree.

#include <cstddef>
#include <oascpp/schema/compiled_schema.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp::openapi {

struct Info {
  std::string title;
  std::string summary;
  std::string description;
  std::string version;
  schema::DocumentRef source;
};

struct MediaType {
  std::string media_type;
  schema::SchemaId schema = schema::no_schema;
  schema::SchemaId item_schema = schema::no_schema;
  schema::DocumentRef source;
};

struct Parameter {
  std::string name;
  std::string location;
  bool required = false;
  bool deprecated = false;
  schema::SchemaId schema = schema::no_schema;
  schema::DocumentRef source;
};

struct RequestBody {
  std::string description;
  bool required = false;
  std::vector<MediaType> content;
  schema::DocumentRef source;

  [[nodiscard]] const MediaType* find_media_type(std::string_view media_type) const noexcept;
};

struct Response {
  std::string status;
  std::string description;
  std::vector<MediaType> content;
  schema::DocumentRef source;

  [[nodiscard]] const MediaType* find_media_type(std::string_view media_type) const noexcept;
};

struct Operation {
  std::string method;
  std::string path_template;
  std::string operation_id;
  std::string summary;
  std::string description;
  bool deprecated = false;
  std::vector<Parameter> parameters;
  std::optional<RequestBody> request_body;
  std::vector<Response> responses;
  schema::DocumentRef source;

  [[nodiscard]] const Response* find_response(int status_code) const noexcept;
};

struct PathItem {
  std::string path_template;
  std::string summary;
  std::string description;
  std::vector<std::size_t> operation_indices;
  schema::DocumentRef source;
};

}  // namespace oascpp::openapi
