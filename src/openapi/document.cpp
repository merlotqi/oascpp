/**
 * @file document.cpp
 * @brief Query surface over a lowered Document, plus OperationView and Target.
 *
 * Nothing here parses or validates structure: every function is a lookup,
 * target resolution, or delegation into schema::validate. Lookups are
 * case-insensitive exactly where the specification says so (media types, HTTP
 * methods, "Nxx" response ranges) and exact everywhere else (path templates,
 * operation ids, component names).
 *
 * Request and response targets default access_mode from the direction of the
 * call so that readOnly or writeOnly violations are caught without the caller
 * having to opt in.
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

// Match score for a content key against a concrete media type: 3 exact,
// 2 type wildcard (application/*), 1 full wildcard (*/*), 0 no match.
int media_type_match_score(std::string_view pattern, std::string_view candidate) noexcept {
  const std::size_t pattern_slash = pattern.find('/');
  const std::size_t candidate_slash = candidate.find('/');
  if (pattern_slash == std::string_view::npos || candidate_slash == std::string_view::npos) {
    return ascii_iequals(pattern, candidate) ? 3 : 0;
  }
  const std::string_view pattern_type = pattern.substr(0, pattern_slash);
  const std::string_view pattern_subtype = pattern.substr(pattern_slash + 1);
  const std::string_view candidate_type = candidate.substr(0, candidate_slash);
  const std::string_view candidate_subtype = candidate.substr(candidate_slash + 1);
  if (pattern_type == "*") {
    if (pattern_subtype == "*") {
      return 1;
    }
    return ascii_iequals(pattern_subtype, candidate_subtype) ? 1 : 0;
  }
  if (!ascii_iequals(pattern_type, candidate_type)) {
    return 0;
  }
  if (pattern_subtype == "*") {
    return 2;
  }
  if (ascii_iequals(pattern_subtype, candidate_subtype)) {
    return 3;
  }
  // Structured-syntax suffix ranges such as application/*+json.
  if (pattern_subtype.size() > 1 && pattern_subtype.front() == '*' && pattern_subtype[1] == '+') {
    const std::string_view suffix = pattern_subtype.substr(1);
    if (candidate_subtype.size() >= suffix.size() &&
        ascii_iequals(candidate_subtype.substr(candidate_subtype.size() - suffix.size()), suffix)) {
      return 2;
    }
  }
  return 0;
}

const MediaType* find_media_type_in(const std::vector<MediaType>& content, std::string_view media_type) noexcept {
  // Media type names are case-insensitive and parameters such as "; charset"
  // do not change which schema applies. A concrete request media type matches
  // an exact entry first, then a type range (application/*), then */*.
  const std::string_view needle = strip_media_type(media_type);
  const MediaType* best = nullptr;
  int best_score = 0;
  for (const MediaType& entry : content) {
    const int score = media_type_match_score(strip_media_type(entry.media_type), needle);
    if (score > best_score) {
      best = &entry;
      best_score = score;
    }
  }
  return best;
}

// Matches one path segment template against a concrete segment. Template
// segments may mix literal text and `{param}` placeholders (`/orders/{id}:cancel`,
// `/files/{name}.json`); each placeholder consumes at least one character.
bool match_segment_from(std::string_view segment_template, std::size_t template_position,
                        std::string_view request_segment, std::size_t request_position, bool& has_parameter) noexcept {
  while (template_position < segment_template.size()) {
    if (segment_template[template_position] == '{') {
      const std::size_t close = segment_template.find('}', template_position + 1);
      if (close == std::string_view::npos || close == template_position + 1) {
        return false;
      }
      const std::string_view param_name =
          segment_template.substr(template_position + 1, close - template_position - 1);
      if (param_name.find('{') != std::string_view::npos) {
        return false;
      }
      has_parameter = true;
      const std::size_t literal_start = close + 1;
      std::size_t literal_end = literal_start;
      while (literal_end < segment_template.size() && segment_template[literal_end] != '{') {
        ++literal_end;
      }
      const std::string_view literal = segment_template.substr(literal_start, literal_end - literal_start);
      if (literal.empty()) {
        if (literal_end == segment_template.size()) {
          // Trailing parameter consumes the rest of the request segment.
          return request_position < request_segment.size();
        }
        // Consecutive parameters: split the remaining text at least one char each.
        for (std::size_t split = request_position + 1; split <= request_segment.size(); ++split) {
          if (match_segment_from(segment_template, literal_end, request_segment, split, has_parameter)) {
            return true;
          }
        }
        return false;
      }
      for (std::size_t pos = request_position + 1; pos + literal.size() <= request_segment.size(); ++pos) {
        if (request_segment.substr(pos, literal.size()) == literal &&
            match_segment_from(segment_template, literal_end, request_segment, pos + literal.size(),
                               has_parameter)) {
          return true;
        }
      }
      return false;
    }
    if (request_position >= request_segment.size() ||
        segment_template[template_position] != request_segment[request_position]) {
      return false;
    }
    ++template_position;
    ++request_position;
  }
  return request_position == request_segment.size();
}

bool path_matches_template(std::string_view path_template, std::string_view request_path,
                           std::size_t& literal_segments) noexcept {
  literal_segments = 0;
  if (path_template.empty() || path_template.front() != '/' || request_path.empty() || request_path.front() != '/') {
    return false;
  }

  std::size_t template_position = 0;
  std::size_t request_position = 0;
  while (template_position < path_template.size() || request_position < request_path.size()) {
    if (template_position >= path_template.size() || path_template[template_position] != '/' ||
        request_position >= request_path.size() || request_path[request_position] != '/') {
      return false;
    }
    ++template_position;
    ++request_position;

    const std::size_t template_end = path_template.find('/', template_position);
    const std::size_t request_end = request_path.find('/', request_position);
    const std::string_view template_segment = path_template.substr(
        template_position, template_end == std::string_view::npos ? path_template.size() - template_position
                                                                  : template_end - template_position);
    const std::string_view request_segment = request_path.substr(
        request_position, request_end == std::string_view::npos ? request_path.size() - request_position
                                                                : request_end - request_position);

    bool has_parameter = false;
    if (!match_segment_from(template_segment, 0, request_segment, 0, has_parameter)) {
      return false;
    }
    if (!has_parameter) {
      ++literal_segments;
    }

    template_position = template_end == std::string_view::npos ? path_template.size() : template_end;
    request_position = request_end == std::string_view::npos ? request_path.size() : request_end;
  }
  return true;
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
  oascpp::detail::ValidationResultAccess::add_error(result, std::move(validation_error));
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
    const auto hook = webhook_by_name_.find(path_template);
    if (hook != webhook_by_name_.end() && hook->second < webhooks_.size()) {
      path = &webhooks_[hook->second];
    }
  }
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

const Operation* Document::find_operation_by_path(std::string_view method,
                                                  std::string_view request_path) const noexcept {
  const std::size_t query = request_path.find('?');
  const std::size_t fragment = request_path.find('#');
  std::size_t path_end = request_path.size();
  if (query != std::string_view::npos) {
    path_end = query;
  }
  if (fragment != std::string_view::npos && fragment < path_end) {
    path_end = fragment;
  }
  request_path = request_path.substr(0, path_end);

  if (find_path(request_path) != nullptr) {
    return find_operation(method, request_path);
  }

  const Operation* best = nullptr;
  std::size_t best_literal_segments = 0;
  for (const PathItem& path : paths_) {
    std::size_t literal_segments = 0;
    if (!path_matches_template(path.path_template, request_path, literal_segments) ||
        (best != nullptr && literal_segments <= best_literal_segments)) {
      continue;
    }
    for (std::size_t index : path.operation_indices) {
      if (index < operations_.size() && ascii_iequals(operations_[index].method, method)) {
        best = &operations_[index];
        best_literal_segments = literal_segments;
        break;
      }
    }
  }
  return best;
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

const schema::ValidationOptions& Document::default_validation_options(
    schema::AccessMode default_access) const noexcept {
  switch (default_access) {
    case schema::AccessMode::request:
      return validation_request_;
    case schema::AccessMode::response:
      return validation_response_;
    case schema::AccessMode::none:
    default:
      return validation_none_;
  }
}

const DecodeOptions& Document::default_decode_options() const noexcept { return default_decode_options_; }

Result<Target> Document::schema_target(std::string_view schema_name) const {
  if (!valid()) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "OpenAPI document is not valid"};
  }
  const schema::SchemaId id = find_schema(schema_name);
  if (id == schema::no_schema) {
    return Error{oascpp::schema::SchemaError::schema_invalid,
                 "Component schema not found: " + std::string(schema_name)};
  }
  return Target(this, id, schema::AccessMode::none);
}

Result<OperationView> Document::operation(std::string_view operation_id) const {
  const Operation* op = find_operation(operation_id);
  if (op == nullptr) {
    return Error{oascpp::openapi::OpenApiError::route_not_found, "Operation not found: " + std::string(operation_id)};
  }
  return OperationView(this, op);
}

Result<OperationView> Document::operation(std::string_view method, std::string_view path_template) const {
  const Operation* op = find_operation(method, path_template);
  if (op == nullptr) {
    return Error{oascpp::openapi::OpenApiError::route_not_found,
                 "Operation not found: " + std::string(method) + " " + std::string(path_template)};
  }
  return OperationView(this, op);
}

Result<OperationView> Document::operation_by_path(std::string_view method, std::string_view request_path) const {
  const Operation* op = find_operation_by_path(method, request_path);
  if (op == nullptr) {
    return Error{oascpp::openapi::OpenApiError::route_not_found,
                 "Operation not found: " + std::string(method) + " " + std::string(request_path)};
  }
  return OperationView(this, op);
}

ValidationResult Target::validate(ValueView instance) const {
  if (!valid()) {
    return make_error_result(Error{oascpp::schema::SchemaError::schema_invalid, "OpenAPI target is not valid"});
  }
  return schema::validate(doc_->schemas(), schema_id_, instance, doc_->default_validation_options(default_access_));
}

ValidationResult Target::validate(ValueView instance, const schema::ValidationOptions& options) const {
  if (!valid()) {
    return make_error_result(Error{oascpp::schema::SchemaError::schema_invalid, "OpenAPI target is not valid"});
  }
  if (options.access_mode == schema::AccessMode::none && default_access_ != schema::AccessMode::none) {
    schema::ValidationOptions effective = options;
    effective.access_mode = default_access_;
    return schema::validate(doc_->schemas(), schema_id_, instance, effective);
  }
  return schema::validate(doc_->schemas(), schema_id_, instance, options);
}

Result<Target> OperationView::request_body(std::string_view media_type) const {
  if (!valid()) {
    return Error{oascpp::openapi::OpenApiError::route_not_found, "Operation not found"};
  }
  if (!op_->request_body.has_value()) {
    return Error{oascpp::openapi::OpenApiError::request_body_missing, "Operation has no request body"};
  }
  const MediaType* mt = op_->request_body->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{oascpp::openapi::OpenApiError::media_type_unsupported,
                 "Unsupported request media type: " + std::string(media_type)};
  }
  if (mt->schema == schema::no_schema) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "Request media type has no schema"};
  }
  return Target(doc_, mt->schema, schema::AccessMode::request);
}

Result<Target> OperationView::response(int status_code, std::string_view media_type) const {
  if (!valid()) {
    return Error{oascpp::openapi::OpenApiError::route_not_found, "Operation not found"};
  }
  const Response* resp = op_->find_response(status_code);
  if (resp == nullptr) {
    return Error{oascpp::openapi::OpenApiError::response_status_unmatched,
                 "No matching response for status code " + std::to_string(status_code)};
  }
  const MediaType* mt = resp->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{oascpp::openapi::OpenApiError::media_type_unsupported,
                 "Unsupported response media type: " + std::string(media_type)};
  }
  if (mt->schema == schema::no_schema) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "Response media type has no schema"};
  }
  return Target(doc_, mt->schema, schema::AccessMode::response);
}

// Streaming item helpers deliberately require itemSchema; they never fall back
// to the whole-body schema, which would validate the wrong unit of data.
Result<Target> OperationView::request_item(std::string_view media_type) const {
  if (!valid()) {
    return Error{oascpp::openapi::OpenApiError::route_not_found, "Operation not found"};
  }
  if (!op_->request_body.has_value()) {
    return Error{oascpp::openapi::OpenApiError::request_body_missing, "Operation has no request body"};
  }
  const MediaType* mt = op_->request_body->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{oascpp::openapi::OpenApiError::media_type_unsupported,
                 "Unsupported request media type: " + std::string(media_type)};
  }
  if (mt->item_schema == schema::no_schema) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "media type has no itemSchema"};
  }
  return Target(doc_, mt->item_schema, schema::AccessMode::request);
}

Result<Target> OperationView::response_item(int status_code, std::string_view media_type) const {
  if (!valid()) {
    return Error{oascpp::openapi::OpenApiError::route_not_found, "Operation not found"};
  }
  const Response* resp = op_->find_response(status_code);
  if (resp == nullptr) {
    return Error{oascpp::openapi::OpenApiError::response_status_unmatched,
                 "No matching response for status code " + std::to_string(status_code)};
  }
  const MediaType* mt = resp->find_media_type(media_type);
  if (mt == nullptr) {
    return Error{oascpp::openapi::OpenApiError::media_type_unsupported,
                 "Unsupported response media type: " + std::string(media_type)};
  }
  if (mt->item_schema == schema::no_schema) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "media type has no itemSchema"};
  }
  return Target(doc_, mt->item_schema, schema::AccessMode::response);
}

}  // namespace oascpp::openapi
