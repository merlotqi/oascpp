#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <oascpp/json_pointer.hpp>
#include <oascpp/openapi/document.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../schema/detail/uri.hpp"

namespace oascpp::openapi::detail {

namespace {

constexpr const char* kHttpMethods[] = {
    "get", "put", "post", "delete", "options", "head", "patch", "trace",
};

bool starts_with(std::string_view text, std::string_view prefix) noexcept {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

bool is_valid_openapi_31_version(std::string_view version) noexcept {
  if (!starts_with(version, "3.1.")) {
    return false;
  }
  const std::string_view rest = version.substr(4);
  const std::size_t sep = rest.find_first_of("-+");
  const std::string_view patch = sep == std::string_view::npos ? rest : rest.substr(0, sep);
  if (patch.empty()) {
    return false;
  }
  for (const char ch : patch) {
    if (ch < '0' || ch > '9') {
      return false;
    }
  }
  return true;
}

ValueView descend_pointer(ValueView container, std::string_view token) noexcept {
  if (container.is_object()) {
    return container.find(token);
  }
  if (container.is_array()) {
    if (token.empty() || (token.size() > 1 && token[0] == '0')) {
      return ValueView();
    }
    std::size_t index = 0;
    for (const char ch : token) {
      if (ch < '0' || ch > '9') {
        return ValueView();
      }
      const std::size_t digit = static_cast<std::size_t>(ch - '0');
      if (index > (std::numeric_limits<std::size_t>::max() - digit) / 10) {
        return ValueView();
      }
      index = index * 10 + digit;
    }
    return container.at(index);
  }
  return ValueView();
}

Result<schema::Dialect> detect_default_dialect(ValueView root) {
  if (!root.valid() || !root.is_object()) {
    return schema::Dialect::openapi31;
  }
  const ValueView dialect_val = root.find("jsonSchemaDialect");
  if (!dialect_val.valid()) {
    return schema::Dialect::openapi31;
  }
  if (!dialect_val.is_string()) {
    return Error{ErrorCode::invalid_type, "jsonSchemaDialect must be a string"};
  }
  const std::string_view dialect_uri = dialect_val.as_string();
  if (dialect_uri == "https://json-schema.org/draft/2020-12/schema" ||
      dialect_uri == "http://json-schema.org/draft/2020-12/schema") {
    return schema::Dialect::draft2020_12;
  }
  if (dialect_uri == "https://spec.openapis.org/oas/3.1/dialect/base") {
    return schema::Dialect::openapi31;
  }
  return Error{ErrorCode::unsupported_dialect, "unsupported jsonSchemaDialect: " + std::string(dialect_uri)};
}

schema::CompileOptions make_schema_compile_options(schema::Dialect default_dialect, const CompileOptions& options) {
  schema::CompileOptions schema_opts;
  schema_opts.dialect = schema::Dialect::auto_detect;
  schema_opts.default_dialect = default_dialect;
  schema_opts.registry = options.registry;
  schema_opts.document_loader = options.document_loader;
  schema_opts.base_uri = options.base_uri;
  schema_opts.extension_vocabularies = options.extension_vocabularies;
  schema_opts.max_schemas = options.max_schemas;
  schema_opts.max_documents = options.max_documents;
  schema_opts.max_depth = options.max_depth;
  return schema_opts;
}

Result<std::string> read_optional_string(ValueView obj, std::string_view field_name) {
  const ValueView val = obj.find(field_name);
  if (!val.valid()) {
    return std::string();
  }
  if (!val.is_string()) {
    return Error{ErrorCode::invalid_type, std::string(field_name) + " must be a string"};
  }
  return std::string(val.as_string());
}

Result<bool> read_optional_bool(ValueView obj, std::string_view field_name, bool default_value = false) {
  const ValueView val = obj.find(field_name);
  if (!val.valid()) {
    return default_value;
  }
  if (!val.is_boolean()) {
    return Error{ErrorCode::invalid_type, std::string(field_name) + " must be a boolean"};
  }
  return val.as_boolean();
}

}  // namespace

class OpenApiCompiler {
 public:
  OpenApiCompiler(std::shared_ptr<const ParsedDocument> root_doc, CompileOptions options,
                  Result<schema::Dialect> default_dialect)
      : root_doc_(std::move(root_doc)),
        options_(std::move(options)),
        default_dialect_(std::move(default_dialect)),
        session_(*root_doc_,
                 make_schema_compile_options(default_dialect_.has_value() ? default_dialect_.value()
                                                                          : schema::Dialect::openapi31,
                                             options_)) {
    docs_.push_back(root_doc_.get());
    owned_docs_.push_back(root_doc_);
    doc_uris_.push_back(schema::detail::canonical_uri(options_.base_uri));
    if (!doc_uris_[0].empty()) {
      doc_by_uri_.emplace(doc_uris_[0], 0u);
    }
  }

  Result<Document> compile() {
    const ValueView root = root_doc_->root();
    if (!root.valid() || !root.is_object()) {
      return Error{ErrorCode::invalid_type, "OpenAPI document root must be an object"};
    }

    // Validate openapi version field.
    const ValueView openapi_val = root.find("openapi");
    if (!openapi_val.valid()) {
      return Error{ErrorCode::missing_field, "missing required field: openapi"};
    }
    if (!openapi_val.is_string()) {
      return Error{ErrorCode::invalid_value, "openapi field must be a string"};
    }
    const std::string_view version = openapi_val.as_string();
    if (starts_with(version, "3.0.") || starts_with(version, "2.")) {
      return Error{ErrorCode::unsupported_dialect, "OpenAPI 3.1 is required; found: " + std::string(version)};
    }
    if (!is_valid_openapi_31_version(version)) {
      return Error{ErrorCode::invalid_value, "unsupported or invalid OpenAPI version: " + std::string(version)};
    }
    doc_.openapi_version_ = std::string(version);

    // Validate optional jsonSchemaDialect.
    if (!default_dialect_) {
      return default_dialect_.error();
    }

    // Validate info object.
    const ValueView info_val = root.find("info");
    if (!info_val.valid()) {
      return Error{ErrorCode::missing_field, "missing required field: info"};
    }
    if (!info_val.is_object()) {
      return Error{ErrorCode::invalid_type, "info field must be an object"};
    }
    const ValueView title_val = info_val.find("title");
    if (!title_val.valid()) {
      return Error{ErrorCode::missing_field, "missing required field: info.title"};
    }
    if (!title_val.is_string()) {
      return Error{ErrorCode::invalid_type, "info.title must be a string"};
    }
    const ValueView info_ver_val = info_val.find("version");
    if (!info_ver_val.valid()) {
      return Error{ErrorCode::missing_field, "missing required field: info.version"};
    }
    if (!info_ver_val.is_string()) {
      return Error{ErrorCode::invalid_type, "info.version must be a string"};
    }
    auto info_summary = read_optional_string(info_val, "summary");
    if (!info_summary) {
      return info_summary.error();
    }
    auto info_description = read_optional_string(info_val, "description");
    if (!info_description) {
      return info_description.error();
    }
    doc_.info_.title = std::string(title_val.as_string());
    doc_.info_.version = std::string(info_ver_val.as_string());
    doc_.info_.summary = std::move(info_summary.value());
    doc_.info_.description = std::move(info_description.value());
    doc_.info_.source = schema::DocumentRef{0, info_val.index()};

    // At least one of paths, components, or webhooks must be present.
    const ValueView paths_val = root.find("paths");
    const ValueView components_val = root.find("components");
    const ValueView webhooks_val = root.find("webhooks");
    if (!paths_val.valid() && !components_val.valid() && !webhooks_val.valid()) {
      return Error{ErrorCode::missing_field, "OpenAPI document must contain at least one of paths, components, or webhooks"};
    }
    if (webhooks_val.valid() && !webhooks_val.is_object()) {
      return Error{ErrorCode::invalid_type, "webhooks must be an object"};
    }

    // Compile components.schemas.
    if (components_val.valid()) {
      if (!components_val.is_object()) {
        return Error{ErrorCode::invalid_type, "components must be an object"};
      }
      const ValueView schemas_val = components_val.find("schemas");
      if (schemas_val.valid()) {
        if (!schemas_val.is_object()) {
          return Error{ErrorCode::invalid_type, "components.schemas must be an object"};
        }
        for (const ValueView member : schemas_val) {
          const Result<schema::SchemaId> id = add_schema_entry(schema::DocumentRef{0, member.index()});
          if (!id) {
            return id.error();
          }
          doc_.component_schemas_[std::string(member.key())] = id.value();
        }
      }
    }

    // Compile paths.
    if (paths_val.valid()) {
      if (!paths_val.is_object()) {
        return Error{ErrorCode::invalid_type, "paths must be an object"};
      }
      for (const ValueView path_member : paths_val) {
        const Result<void> status = compile_path_item(path_member);
        if (!status) {
          return status.error();
        }
      }
    }

    // Finalize schema compilation session if any schemas were registered.
    if (has_schema_entries_) {
      Result<schema::CompiledSchema> compiled = std::move(session_).finish();
      if (!compiled) {
        return compiled.error();
      }
      doc_.compiled_schemas_ = std::move(compiled.value());
    }

    doc_.root_document_ = std::move(root_doc_);
    doc_.documents_ = std::move(owned_docs_);
    return std::move(doc_);
  }

 private:
  Result<schema::SchemaId> add_schema_entry(schema::DocumentRef ref) {
    has_schema_entries_ = true;
    return session_.add_entry(ref);
  }

  Result<std::uint32_t> load_external_document(const std::string& target_base, std::string_view ref_str) {
    const auto existing = doc_by_uri_.find(target_base);
    if (existing != doc_by_uri_.end()) {
      return existing->second;
    }

    std::shared_ptr<const ParsedDocument> loaded;
    if (options_.registry != nullptr) {
      loaded = options_.registry->find(target_base);
    }
    if (loaded == nullptr && options_.document_loader) {
      Result<std::shared_ptr<const ParsedDocument>> loaded_res = options_.document_loader(target_base);
      if (loaded_res) {
        loaded = std::move(loaded_res.value());
      } else {
        return Error{ErrorCode::unresolved_reference,
                     "failed to load external OpenAPI reference " + std::string(ref_str) + ": " +
                         loaded_res.error().message};
      }
    }
    if (loaded == nullptr) {
      return Error{ErrorCode::unresolved_reference, "unresolved external OpenAPI $ref: " + std::string(ref_str)};
    }

    const ParsedDocument* raw_ptr = loaded.get();
    std::shared_ptr<const ParsedDocument> kept = loaded;
    const Result<std::uint32_t> added = session_.add_document(target_base, std::move(loaded));
    if (!added) {
      return added.error();
    }
    const std::uint32_t doc_index = added.value();
    if (doc_index >= docs_.size()) {
      docs_.resize(static_cast<std::size_t>(doc_index) + 1, nullptr);
      owned_docs_.resize(static_cast<std::size_t>(doc_index) + 1);
      doc_uris_.resize(static_cast<std::size_t>(doc_index) + 1);
    }
    if (docs_[doc_index] == nullptr) {
      docs_[doc_index] = raw_ptr;
      owned_docs_[doc_index] = std::move(kept);
      doc_uris_[doc_index] = target_base;
    }
    doc_by_uri_[target_base] = doc_index;
    return doc_index;
  }

  Result<void> resolve_ref_object(std::uint32_t doc_index, ValueView obj, std::uint32_t& out_doc,
                                  ValueView& out_view) {
    std::vector<std::uint64_t> active;
    while (obj.valid() && obj.is_object()) {
      const ValueView ref_val = obj.find("$ref");
      if (!ref_val.valid()) {
        break;
      }
      if (!ref_val.is_string()) {
        return Error{ErrorCode::invalid_type, "$ref must be a string"};
      }
      const std::uint64_t key = (static_cast<std::uint64_t>(doc_index) << 32) | obj.index();
      if (std::find(active.begin(), active.end(), key) != active.end()) {
        return Error{ErrorCode::circular_reference,
                     "circular OpenAPI $ref detected: " + std::string(ref_val.as_string())};
      }
      if (active.size() >= options_.max_depth) {
        return Error{ErrorCode::schema_invalid, "OpenAPI $ref nesting exceeds max_depth"};
      }
      active.push_back(key);

      const std::string_view ref_str = ref_val.as_string();
      if (ref_str.empty()) {
        return Error{ErrorCode::unresolved_reference, "empty OpenAPI $ref"};
      }

      const std::string resolved = schema::detail::resolve_uri(doc_uris_[doc_index], ref_str);
      const std::string target_base = schema::detail::canonical_uri(resolved);
      const std::string_view fragment = schema::detail::uri_fragment(resolved);

      std::uint32_t target_doc = doc_index;
      if (!target_base.empty() && target_base != doc_uris_[doc_index]) {
        const Result<std::uint32_t> loaded_doc = load_external_document(target_base, ref_str);
        if (!loaded_doc) {
          return loaded_doc.error();
        }
        target_doc = loaded_doc.value();
      }

      if (target_doc >= docs_.size() || docs_[target_doc] == nullptr) {
        return Error{ErrorCode::unresolved_reference, "missing document for OpenAPI $ref: " + std::string(ref_str)};
      }

      ValueView target = docs_[target_doc]->root();
      if (!fragment.empty()) {
        if (fragment.front() != '/') {
          return Error{ErrorCode::unresolved_reference,
                       "OpenAPI $ref fragment must be a JSON Pointer: " + std::string(ref_str)};
        }
        std::size_t pos = 0;
        while (pos < fragment.size()) {
          const std::size_t start = pos + 1;
          std::size_t end = fragment.find('/', start);
          if (end == std::string_view::npos) {
            end = fragment.size();
          }
          const std::string token =
              unescape_pointer_token(schema::detail::percent_decode(fragment.substr(start, end - start)));
          target = descend_pointer(target, token);
          if (!target.valid()) {
            return Error{ErrorCode::unresolved_reference, "unresolved OpenAPI $ref: " + std::string(ref_str)};
          }
          pos = end;
        }
      }

      if (!target.valid()) {
        return Error{ErrorCode::unresolved_reference, "unresolved OpenAPI $ref: " + std::string(ref_str)};
      }
      doc_index = target_doc;
      obj = target;
    }

    if (!obj.valid() || !obj.is_object()) {
      return Error{ErrorCode::invalid_type, "OpenAPI object must be a JSON object"};
    }
    out_doc = doc_index;
    out_view = obj;
    return Result<void>{};
  }

  Result<Parameter> parse_parameter(std::uint32_t doc_index, ValueView raw) {
    std::uint32_t param_doc = doc_index;
    ValueView param_view;
    const Result<void> resolved = resolve_ref_object(doc_index, raw, param_doc, param_view);
    if (!resolved) {
      return resolved.error();
    }

    const ValueView name_val = param_view.find("name");
    if (!name_val.valid()) {
      return Error{ErrorCode::missing_field, "parameter is missing required field: name"};
    }
    if (!name_val.is_string()) {
      return Error{ErrorCode::invalid_type, "parameter.name must be a string"};
    }

    const ValueView in_val = param_view.find("in");
    if (!in_val.valid()) {
      return Error{ErrorCode::missing_field, "parameter is missing required field: in"};
    }
    if (!in_val.is_string()) {
      return Error{ErrorCode::invalid_type, "parameter.in must be a string"};
    }

    const Result<bool> required = read_optional_bool(param_view, "required", false);
    if (!required) {
      return required.error();
    }
    const Result<bool> deprecated = read_optional_bool(param_view, "deprecated", false);
    if (!deprecated) {
      return deprecated.error();
    }

    Parameter param;
    param.name = std::string(name_val.as_string());
    param.location = std::string(in_val.as_string());
    param.required = required.value();
    param.deprecated = deprecated.value();
    param.source = schema::DocumentRef{param_doc, param_view.index()};

    const ValueView schema_val = param_view.find("schema");
    if (schema_val.valid()) {
      const Result<schema::SchemaId> id = add_schema_entry(schema::DocumentRef{param_doc, schema_val.index()});
      if (!id) {
        return id.error();
      }
      param.schema = id.value();
    }
    return param;
  }

  Result<std::vector<Parameter>> parse_parameters(std::uint32_t doc_index, ValueView params_val) {
    if (!params_val.is_array()) {
      return Error{ErrorCode::invalid_type, "parameters must be an array"};
    }
    std::vector<Parameter> result;
    result.reserve(params_val.size());
    for (const ValueView elem : params_val) {
      Result<Parameter> param = parse_parameter(doc_index, elem);
      if (!param) {
        return param.error();
      }
      result.push_back(std::move(param.value()));
    }
    return result;
  }

  Result<std::vector<MediaType>> parse_content(std::uint32_t doc_index, ValueView content_val) {
    if (!content_val.is_object()) {
      return Error{ErrorCode::invalid_type, "content must be an object"};
    }
    std::vector<MediaType> media_types;
    media_types.reserve(content_val.size());
    for (const ValueView member : content_val) {
      if (!member.is_object()) {
        return Error{ErrorCode::invalid_type, "media type object must be an object"};
      }
      MediaType mt;
      mt.media_type = std::string(member.key());
      mt.source = schema::DocumentRef{doc_index, member.index()};
      const ValueView schema_val = member.find("schema");
      if (schema_val.valid()) {
        const Result<schema::SchemaId> id = add_schema_entry(schema::DocumentRef{doc_index, schema_val.index()});
        if (!id) {
          return id.error();
        }
        mt.schema = id.value();
      }
      media_types.push_back(std::move(mt));
    }
    return media_types;
  }

  Result<RequestBody> parse_request_body(std::uint32_t doc_index, ValueView raw) {
    std::uint32_t rb_doc = doc_index;
    ValueView rb_view;
    const Result<void> resolved = resolve_ref_object(doc_index, raw, rb_doc, rb_view);
    if (!resolved) {
      return resolved.error();
    }

    auto description = read_optional_string(rb_view, "description");
    if (!description) {
      return description.error();
    }
    const Result<bool> required = read_optional_bool(rb_view, "required", false);
    if (!required) {
      return required.error();
    }

    RequestBody rb;
    rb.description = std::move(description.value());
    rb.required = required.value();
    rb.source = schema::DocumentRef{rb_doc, rb_view.index()};

    const ValueView content_val = rb_view.find("content");
    if (content_val.valid()) {
      Result<std::vector<MediaType>> content = parse_content(rb_doc, content_val);
      if (!content) {
        return content.error();
      }
      rb.content = std::move(content.value());
    }
    return rb;
  }

  Result<Response> parse_response(std::uint32_t doc_index, std::string_view status, ValueView raw) {
    std::uint32_t resp_doc = doc_index;
    ValueView resp_view;
    const Result<void> resolved = resolve_ref_object(doc_index, raw, resp_doc, resp_view);
    if (!resolved) {
      return resolved.error();
    }

    auto description = read_optional_string(resp_view, "description");
    if (!description) {
      return description.error();
    }

    Response resp;
    resp.status = std::string(status);
    resp.description = std::move(description.value());
    resp.source = schema::DocumentRef{resp_doc, resp_view.index()};

    const ValueView content_val = resp_view.find("content");
    if (content_val.valid()) {
      Result<std::vector<MediaType>> content = parse_content(resp_doc, content_val);
      if (!content) {
        return content.error();
      }
      resp.content = std::move(content.value());
    }
    return resp;
  }

  Result<void> compile_path_item(ValueView path_member) {
    const std::string_view path_template = path_member.key();
    if (path_template.empty() || path_template.front() != '/') {
      return Error{ErrorCode::invalid_value, "path template must start with '/': " + std::string(path_template)};
    }

    std::uint32_t path_doc = 0;
    ValueView path_view;
    const Result<void> resolved = resolve_ref_object(0, path_member, path_doc, path_view);
    if (!resolved) {
      return resolved.error();
    }

    auto path_summary = read_optional_string(path_view, "summary");
    if (!path_summary) {
      return path_summary.error();
    }
    auto path_description = read_optional_string(path_view, "description");
    if (!path_description) {
      return path_description.error();
    }

    std::vector<Parameter> path_params;
    const ValueView path_params_val = path_view.find("parameters");
    if (path_params_val.valid()) {
      Result<std::vector<Parameter>> parsed_params = parse_parameters(path_doc, path_params_val);
      if (!parsed_params) {
        return parsed_params.error();
      }
      path_params = std::move(parsed_params.value());
    }

    PathItem path_item;
    path_item.path_template = std::string(path_template);
    path_item.summary = std::move(path_summary.value());
    path_item.description = std::move(path_description.value());
    path_item.source = schema::DocumentRef{path_doc, path_view.index()};

    for (const char* method : kHttpMethods) {
      const ValueView op_view = path_view.find(method);
      if (!op_view.valid()) {
        continue;
      }
      if (!op_view.is_object()) {
        return Error{ErrorCode::invalid_type,
                     "operation " + std::string(method) + " on " + path_item.path_template + " must be an object"};
      }

      Operation op;
      op.method = method;
      op.path_template = path_item.path_template;
      op.source = schema::DocumentRef{path_doc, op_view.index()};

      const ValueView op_id_val = op_view.find("operationId");
      if (op_id_val.valid()) {
        if (!op_id_val.is_string()) {
          return Error{ErrorCode::invalid_type, "operationId must be a string"};
        }
        const std::string_view op_id = op_id_val.as_string();
        if (op_id.empty()) {
          return Error{ErrorCode::invalid_value, "operationId must not be empty"};
        }
        if (doc_.operation_by_id_.find(op_id) != doc_.operation_by_id_.end()) {
          return Error{ErrorCode::invalid_value, "duplicate operationId: " + std::string(op_id)};
        }
        op.operation_id = std::string(op_id);
      }

      auto op_summary = read_optional_string(op_view, "summary");
      if (!op_summary) {
        return op_summary.error();
      }
      auto op_description = read_optional_string(op_view, "description");
      if (!op_description) {
        return op_description.error();
      }
      const Result<bool> op_deprecated = read_optional_bool(op_view, "deprecated", false);
      if (!op_deprecated) {
        return op_deprecated.error();
      }
      op.summary = std::move(op_summary.value());
      op.description = std::move(op_description.value());
      op.deprecated = op_deprecated.value();

      // Merge path-level and operation-level parameters.
      op.parameters = path_params;
      const ValueView op_params_val = op_view.find("parameters");
      if (op_params_val.valid()) {
        Result<std::vector<Parameter>> op_params = parse_parameters(path_doc, op_params_val);
        if (!op_params) {
          return op_params.error();
        }
        for (Parameter& param : op_params.value()) {
          auto it = std::find_if(op.parameters.begin(), op.parameters.end(), [&](const Parameter& existing) {
            return existing.name == param.name && existing.location == param.location;
          });
          if (it != op.parameters.end()) {
            *it = std::move(param);
          } else {
            op.parameters.push_back(std::move(param));
          }
        }
      }

      // Parse optional requestBody.
      const ValueView rb_val = op_view.find("requestBody");
      if (rb_val.valid()) {
        Result<RequestBody> rb = parse_request_body(path_doc, rb_val);
        if (!rb) {
          return rb.error();
        }
        op.request_body = std::move(rb.value());
      }

      // Parse responses.
      const ValueView responses_val = op_view.find("responses");
      if (responses_val.valid()) {
        if (!responses_val.is_object()) {
          return Error{ErrorCode::invalid_type, "responses must be an object"};
        }
        op.responses.reserve(responses_val.size());
        for (const ValueView resp_member : responses_val) {
          Result<Response> resp = parse_response(path_doc, resp_member.key(), resp_member);
          if (!resp) {
            return resp.error();
          }
          op.responses.push_back(std::move(resp.value()));
        }
      }

      const std::size_t op_index = doc_.operations_.size();
      if (!op.operation_id.empty()) {
        doc_.operation_by_id_.emplace(op.operation_id, op_index);
      }
      doc_.operations_.push_back(std::move(op));
      path_item.operation_indices.push_back(op_index);
    }

    const std::size_t path_index = doc_.paths_.size();
    doc_.path_by_template_[path_item.path_template] = path_index;
    doc_.paths_.push_back(std::move(path_item));
    return Result<void>{};
  }

  std::shared_ptr<const ParsedDocument> root_doc_;
  CompileOptions options_;
  Result<schema::Dialect> default_dialect_;
  std::vector<const ParsedDocument*> docs_;
  std::vector<std::shared_ptr<const ParsedDocument>> owned_docs_;
  std::vector<std::string> doc_uris_;
  std::unordered_map<std::string, std::uint32_t> doc_by_uri_;
  schema::SchemaCompileSession session_;
  bool has_schema_entries_ = false;
  Document doc_;
};

}  // namespace oascpp::openapi::detail

namespace oascpp::openapi {

Result<Document> Document::compile(ParsedDocument document, CompileOptions options) {
  auto root_doc = std::make_shared<const ParsedDocument>(std::move(document));
  Result<schema::Dialect> default_dialect = detail::detect_default_dialect(root_doc->root());
  detail::OpenApiCompiler compiler(std::move(root_doc), std::move(options), std::move(default_dialect));
  return compiler.compile();
}

}  // namespace oascpp::openapi
