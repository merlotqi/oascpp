/**
 * @file document.cpp
 * @brief Query surface over a lowered Document, plus the validate_* entry points.
 *
 * Nothing here parses or validates structure: every function is a lookup or a
 * delegation into schema::validate. Lookups are case-insensitive exactly where the
 * specification says so (media types, HTTP methods, "Nxx" response ranges) and
 * exact everywhere else (path templates, operation ids, component names).
 *
 * The validate_* family resolves a target schema first, then delegates, and
 * defaults access_mode from the direction of the call so that a readOnly or
 * writeOnly violation is caught without the caller having to opt in.
 */

#include <oascpp/openapi/document.hpp>
#include <string>
#include <string_view>
#include <utility>

namespace oascpp::openapi {

namespace {

constexpr bool is_ascii_space(char ch) noexcept { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; }

constexpr char ascii_lower(char ch) noexcept {
  return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

bool ascii_iequals(std::string_view lhs, std::string_view rhs) noexcept {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (std::size_t i = 0; i < lhs.size(); ++i) {
    if (ascii_lower(lhs[i]) != ascii_lower(rhs[i])) {
      return false;
    }
  }
  return true;
}

std::string_view strip_media_type(std::string_view mt) noexcept {
  const std::size_t semi = mt.find(';');
  if (semi != std::string_view::npos) {
    mt = mt.substr(0, semi);
  }
  while (!mt.empty() && is_ascii_space(mt.front())) {
    mt.remove_prefix(1);
  }
  while (!mt.empty() && is_ascii_space(mt.back())) {
    mt.remove_suffix(1);
  }
  return mt;
}

const MediaType* find_media_type_in(const std::vector<MediaType>& content, std::string_view media_type) noexcept {
  // Media type names are case-insensitive and parameters such as "; charset"
  // do not change which schema applies.
  const std::string_view needle = strip_media_type(media_type);
  for (const MediaType& entry : content) {
    if (ascii_iequals(strip_media_type(entry.media_type), needle)) {
      return &entry;
    }
  }
  return nullptr;
}

std::string_view format_non_negative_int(int value, char (&buffer)[16]) noexcept {
  if (value == 0) {
    buffer[0] = '0';
    return std::string_view(buffer, 1);
  }
  std::size_t pos = sizeof(buffer);
  int remaining = value;
  while (remaining > 0 && pos > 0) {
    --pos;
    buffer[pos] = static_cast<char>('0' + (remaining % 10));
    remaining /= 10;
  }
  return std::string_view(buffer + pos, sizeof(buffer) - pos);
}

// Target resolution uses Result<T> internally; validation callers expect a
// ValidationResult, so lift a resolution failure into a diagnostic.
ValidationResult make_error_result(const Error& error) {
  ValidationResult result;
  ValidationError validation_error;
  validation_error.code = error.code;
  validation_error.message = error.message;
  result.add_error(std::move(validation_error));
  return result;
}

}  // namespace

const MediaType* RequestBody::find_media_type(std::string_view media_type) const noexcept {
  return find_media_type_in(content, media_type);
}

const MediaType* Response::find_media_type(std::string_view media_type) const noexcept {
  return find_media_type_in(content, media_type);
}

const Response* Operation::find_response(int status_code) const noexcept {
  // Precedence matters: exact status, then "Nxx" range, then "default".
  if (status_code >= 0) {
    char exact_buf[16];
    const std::string_view exact = format_non_negative_int(status_code, exact_buf);
    for (const Response& response : responses) {
      if (response.status == exact) {
        return &response;
      }
    }
  }

  if (status_code >= 100 && status_code <= 599) {
    const char range_buf[3] = {static_cast<char>('0' + (status_code / 100)), 'x', 'x'};
    const std::string_view range(range_buf, 3);
    for (const Response& response : responses) {
      if (ascii_iequals(response.status, range)) {
        return &response;
      }
    }
  }

  for (const Response& response : responses) {
    if (response.status == "default") {
      return &response;
    }
  }

  return nullptr;
}

bool Document::valid() const noexcept { return root_document_ != nullptr && !openapi_version_.empty(); }

SpecVersion Document::spec_version() const noexcept { return spec_version_; }

std::string_view Document::openapi_version() const noexcept { return openapi_version_; }

const Info& Document::info() const noexcept { return info_; }

const schema::CompiledSchema& Document::schemas() const noexcept { return compiled_schemas_; }

/**
 * Resolves a DocumentRef to a view, in three tiers: the compiled schema graph
 * first (it owns the root and every external document it loaded), then the
 * OpenAPI compiler's own document list for files that contributed no schemas,
 * then the root document as a last resort. Returning an invalid view instead of
 * asserting keeps source_view() usable from diagnostics on a half-built Document.
 */
ValueView Document::source_view(schema::DocumentRef ref) const noexcept {
  if (compiled_schemas_.document_count() > ref.doc_index) {
    return compiled_schemas_.value_view(ref);
  }
  if (ref.doc_index < documents_.size() && documents_[ref.doc_index] != nullptr) {
    return ValueView(documents_[ref.doc_index].get(), ref.node_index);
  }
  if (ref.doc_index == 0 && root_document_ != nullptr) {
    return ValueView(root_document_.get(), ref.node_index);
  }
  return ValueView();
}

schema::SchemaId Document::find_schema(std::string_view name) const noexcept {
  const auto it = component_schemas_.find(name);
  return it == component_schemas_.end() ? schema::no_schema : it->second;
}

const Operation* Document::find_operation(std::string_view operation_id) const noexcept {
  const auto it = operation_by_id_.find(operation_id);
  if (it == operation_by_id_.end() || it->second >= operations_.size()) {
    return nullptr;
  }
  return &operations_[it->second];
}

const Operation* Document::find_operation(std::string_view method, std::string_view path_template) const noexcept {
  const PathItem* path = find_path(path_template);
  if (path == nullptr) {
    return nullptr;
  }
  for (std::size_t index : path->operation_indices) {
    if (index < operations_.size() && ascii_iequals(operations_[index].method, method)) {
      return &operations_[index];
    }
  }
  return nullptr;
}

const PathItem* Document::find_path(std::string_view path_template) const noexcept {
  const auto it = path_by_template_.find(path_template);
  if (it == path_by_template_.end() || it->second >= paths_.size()) {
    return nullptr;
  }
  return &paths_[it->second];
}

const std::vector<Operation>& Document::operations() const noexcept { return operations_; }

const std::vector<PathItem>& Document::paths() const noexcept { return paths_; }

Result<schema::SchemaId> Document::resolve_schema_target(std::string_view schema_name) const {
  if (!valid()) {
    return Error{ErrorCode::schema_invalid, "OpenAPI document is not valid"};
  }
  const schema::SchemaId id = find_schema(schema_name);
  if (id == schema::no_schema) {
    return Error{ErrorCode::schema_invalid, "Component schema not found: " + std::string(schema_name)};
  }
  return id;
}

Result<schema::SchemaId> Document::resolve_request_body_target(const Operation* op, std::string_view media_type) const {
  if (op == nullptr) {
    return Error{ErrorCode::route_not_found, "Operation not found"};
  }
  if (!op->request_body.has_value()) {
    return Error{ErrorCode::request_body_missing, "Operation has no request body"};
  }
  const MediaType* mt = op->request_body->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{ErrorCode::media_type_unsupported, "Unsupported request media type: " + std::string(media_type)};
  }
  if (mt->schema == schema::no_schema) {
    return Error{ErrorCode::schema_invalid, "Request media type has no schema"};
  }
  return mt->schema;
}

Result<schema::SchemaId> Document::resolve_response_body_target(const Operation* op, int status_code,
                                                                std::string_view media_type) const {
  if (op == nullptr) {
    return Error{ErrorCode::route_not_found, "Operation not found"};
  }
  const Response* response = op->find_response(status_code);
  if (response == nullptr) {
    return Error{ErrorCode::response_status_unmatched,
                 "No matching response for status code " + std::to_string(status_code)};
  }
  const MediaType* mt = response->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{ErrorCode::media_type_unsupported, "Unsupported response media type: " + std::string(media_type)};
  }
  if (mt->schema == schema::no_schema) {
    return Error{ErrorCode::schema_invalid, "Response media type has no schema"};
  }
  return mt->schema;
}

// Streaming item helpers deliberately require itemSchema; they never fall back
// to the whole-body schema, which would validate the wrong unit of data.
Result<schema::SchemaId> Document::resolve_request_item_target(const Operation* op, std::string_view media_type) const {
  if (op == nullptr) {
    return Error{ErrorCode::route_not_found, "Operation not found"};
  }
  if (!op->request_body.has_value()) {
    return Error{ErrorCode::request_body_missing, "Operation has no request body"};
  }
  const MediaType* mt = op->request_body->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{ErrorCode::media_type_unsupported, "Unsupported request media type: " + std::string(media_type)};
  }
  if (mt->item_schema == schema::no_schema) {
    return Error{ErrorCode::schema_invalid, "media type has no itemSchema"};
  }
  return mt->item_schema;
}

Result<schema::SchemaId> Document::resolve_response_item_target(const Operation* op, int status_code,
                                                                std::string_view media_type) const {
  if (op == nullptr) {
    return Error{ErrorCode::route_not_found, "Operation not found"};
  }
  const Response* response = op->find_response(status_code);
  if (response == nullptr) {
    return Error{ErrorCode::response_status_unmatched,
                 "No matching response for status code " + std::to_string(status_code)};
  }
  const MediaType* mt = response->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{ErrorCode::media_type_unsupported, "Unsupported response media type: " + std::string(media_type)};
  }
  if (mt->item_schema == schema::no_schema) {
    return Error{ErrorCode::schema_invalid, "media type has no itemSchema"};
  }
  return mt->item_schema;
}

// validate_schema() and the eight request/response overloads below are written out
// by hand rather than generated: they are declared in the public header, and a
// template would drag the resolve_* helpers into it. They differ only in the
// resolver they call and the access mode they default to.
ValidationResult Document::validate_schema(std::string_view schema_name, ValueView instance,
                                           schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target = resolve_schema_target(schema_name);
  if (!target) {
    return make_error_result(target.error());
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_request_body(std::string_view operation_id, std::string_view media_type,
                                                 ValueView instance, schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target = resolve_request_body_target(find_operation(operation_id), media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  // Defaulting only from `none` lets callers force response semantics on a
  // request when they deliberately need to.
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::request;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_request_body(std::string_view method, std::string_view path_template,
                                                 std::string_view media_type, ValueView instance,
                                                 schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target =
      resolve_request_body_target(find_operation(method, path_template), media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::request;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_response_body(std::string_view operation_id, int status_code,
                                                  std::string_view media_type, ValueView instance,
                                                  schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target =
      resolve_response_body_target(find_operation(operation_id), status_code, media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::response;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_response_body(std::string_view method, std::string_view path_template,
                                                  int status_code, std::string_view media_type, ValueView instance,
                                                  schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target =
      resolve_response_body_target(find_operation(method, path_template), status_code, media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::response;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_request_item(std::string_view operation_id, std::string_view media_type,
                                                 ValueView instance, schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target = resolve_request_item_target(find_operation(operation_id), media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::request;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_request_item(std::string_view method, std::string_view path_template,
                                                 std::string_view media_type, ValueView instance,
                                                 schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target =
      resolve_request_item_target(find_operation(method, path_template), media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::request;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_response_item(std::string_view operation_id, int status_code,
                                                  std::string_view media_type, ValueView instance,
                                                  schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target =
      resolve_response_item_target(find_operation(operation_id), status_code, media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::response;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

ValidationResult Document::validate_response_item(std::string_view method, std::string_view path_template,
                                                  int status_code, std::string_view media_type, ValueView instance,
                                                  schema::ValidationOptions options) const {
  const Result<schema::SchemaId> target =
      resolve_response_item_target(find_operation(method, path_template), status_code, media_type);
  if (!target) {
    return make_error_result(target.error());
  }
  if (options.access_mode == schema::AccessMode::none) {
    options.access_mode = schema::AccessMode::response;
  }
  return schema::validate(compiled_schemas_, target.value(), instance, std::move(options));
}

}  // namespace oascpp::openapi
