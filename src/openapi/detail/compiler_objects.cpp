/**
 * @file compiler_objects.cpp
 * @brief Lowering of the non-schema OpenAPI objects into model.hpp structs.
 *
 * Paths, operations, parameters, media types, request bodies and responses are
 * parsed here; anything schema-valued is handed to the schema session instead, so
 * this file never compiles a JSON Schema. Two conventions run through it:
 *
 *  - names come from the enclosing object, not from the target: a path template,
 *    a media type and a response status keep the key they were written under even
 *    when the value was reached through a $ref;
 *  - a $ref chain is followed eagerly and only for objects, with an explicit
 *    active set, because the schema compiler's memoisation does not cover them.
 *
 * Version gating is a SpecProfile query, never a SpecVersion comparison, so all
 * 3.0/3.1/3.2 differences stay in one table.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "compiler_state.hpp"

namespace oascpp::openapi::detail {

namespace {

// Methods available in every supported version. `query` is deliberately
// absent here: it only becomes standard in OpenAPI 3.2.
constexpr const char* kHttpMethods[] = {
    "get", "put", "post", "delete", "options", "head", "patch", "trace",
};

constexpr const char* kAllStandardHttpMethods[] = {
    "get", "put", "post", "delete", "options", "head", "patch", "trace", "query",
};

constexpr char ascii_lower_char(char ch) noexcept {
  return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

std::string ascii_lower_string(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char ch : text) {
    out.push_back(ascii_lower_char(ch));
  }
  return out;
}

bool is_standard_http_method(std::string_view lower_method) noexcept {
  for (const char* standard : kAllStandardHttpMethods) {
    if (lower_method == standard) {
      return true;
    }
  }
  return false;
}

}  // namespace

// Both helpers distinguish "absent" from "present but wrong type": absent yields
// the default and no error, a wrong type is a hard invalid_type. Callers rely on
// that to keep optional fields genuinely optional while still rejecting typos.
Result<std::string> read_optional_string(ValueView obj, std::string_view field_name) {
  const ValueView val = obj.find(field_name);
  if (!val.valid()) {
    return std::string();
  }
  if (!val.is_string()) {
    return Error{CoreError::invalid_type, std::string(field_name) + " must be a string"};
  }
  return std::string(val.as_string());
}

Result<bool> read_optional_bool(ValueView obj, std::string_view field_name, bool default_value) {
  const ValueView val = obj.find(field_name);
  if (!val.valid()) {
    return default_value;
  }
  if (!val.is_boolean()) {
    return Error{CoreError::invalid_type, std::string(field_name) + " must be a boolean"};
  }
  return val.as_boolean();
}

/**
 * `name` and `in` are the only required fields; everything else is optional with a
 * documented default. A parameter carries its payload either in `schema` or in a
 * one-entry `content` map, and `schema` wins when both are present, which is what
 * the specification implies by making `content` the alternative spelling.
 *
 * `in: querystring` is 3.2-only and rejected by profile here rather than at the
 * operation level, so the error points at the offending parameter.
 */
Result<Parameter> OpenApiCompiler::parse_parameter(std::uint32_t doc_index, ValueView raw) {
  std::uint32_t param_doc = doc_index;
  ValueView param_view;
  const Result<void> resolved = resolve_ref_object(doc_index, raw, param_doc, param_view);
  if (!resolved) {
    return resolved.error();
  }

  const ValueView name_val = param_view.find("name");
  if (!name_val.valid()) {
    return Error{CoreError::missing_field, "parameter is missing required field: name"};
  }
  if (!name_val.is_string()) {
    return Error{CoreError::invalid_type, "parameter.name must be a string"};
  }

  const ValueView in_val = param_view.find("in");
  if (!in_val.valid()) {
    return Error{CoreError::missing_field, "parameter is missing required field: in"};
  }
  if (!in_val.is_string()) {
    return Error{CoreError::invalid_type, "parameter.in must be a string"};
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
  if (param.location == "querystring" && !profile_.allows_querystring) {
    return Error{CoreError::invalid_value, "in: querystring is not supported in this OpenAPI version"};
  }
  param.required = required.value();
  param.deprecated = deprecated.value();
  param.source = schema::DocumentRef{param_doc, param_view.index()};

  // A parameter describes its payload either with `schema` or with a one-entry
  // `content` map; the latter is used when `schema` is absent.
  const ValueView schema_val = param_view.find("schema");
  if (schema_val.valid()) {
    const Result<schema::SchemaId> id = add_schema_entry(schema::DocumentRef{param_doc, schema_val.index()});
    if (!id) {
      return id.error();
    }
    param.schema = id.value();
  } else {
    const ValueView content_val = param_view.find("content");
    if (content_val.valid()) {
      Result<std::vector<MediaType>> content = parse_content(param_doc, content_val);
      if (!content) {
        return content.error();
      }
      if (!content.value().empty()) {
        param.schema = content.value().front().schema;
      }
    }
  }
  return param;
}

Result<std::vector<Parameter>> OpenApiCompiler::parse_parameters(std::uint32_t doc_index, ValueView params_val) {
  if (!params_val.is_array()) {
    return Error{CoreError::invalid_type, "parameters must be an array"};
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

/**
 * Lowers a `content` map. A Media Type Object may be a $ref in 3.2 only, and the
 * media type *name* always comes from the key in this map, never from the target
 * of the ref: the same reusable media type can be mounted under several names.
 *
 * `itemSchema` is likewise 3.2-only and is what makes per-item streaming
 * validation possible; it is kept separate from `schema` so a caller cannot
 * accidentally validate a whole body against the item shape.
 */
Result<std::vector<MediaType>> OpenApiCompiler::parse_content(std::uint32_t doc_index, ValueView content_val) {
  if (!content_val.is_object()) {
    return Error{CoreError::invalid_type, "content must be an object"};
  }
  std::vector<MediaType> media_types;
  media_types.reserve(content_val.size());
  for (const ValueView member : content_val) {
    std::uint32_t mt_doc = doc_index;
    ValueView mt_view = member;
    if (member.is_object() && member.find("$ref").valid()) {
      if (!profile_.allows_media_type_ref) {
        return Error{CoreError::unexpected_field, "MediaType $ref is not supported in this OpenAPI version"};
      }
      const Result<void> resolved = resolve_ref_object(doc_index, member, mt_doc, mt_view);
      if (!resolved) {
        return resolved.error();
      }
    } else if (!member.is_object()) {
      return Error{CoreError::invalid_type, "media type object must be an object"};
    }

    // The media type name is the key in the enclosing `content` object, even
    // when the object itself was reached through a $ref.
    MediaType mt;
    mt.media_type = std::string(member.key());
    mt.source = schema::DocumentRef{mt_doc, mt_view.index()};
    const ValueView schema_val = mt_view.find("schema");
    if (schema_val.valid()) {
      const Result<schema::SchemaId> id = add_schema_entry(schema::DocumentRef{mt_doc, schema_val.index()});
      if (!id) {
        return id.error();
      }
      mt.schema = id.value();
    }
    const ValueView item_schema_val = mt_view.find("itemSchema");
    if (item_schema_val.valid()) {
      if (!profile_.allows_item_schema) {
        return Error{CoreError::unexpected_field, "itemSchema is not supported in this OpenAPI version"};
      }
      const Result<schema::SchemaId> id = add_schema_entry(schema::DocumentRef{mt_doc, item_schema_val.index()});
      if (!id) {
        return id.error();
      }
      mt.item_schema = id.value();
    }
    media_types.push_back(std::move(mt));
  }
  return media_types;
}

Result<RequestBody> OpenApiCompiler::parse_request_body(std::uint32_t doc_index, ValueView raw) {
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

// `status` is the key this response was written under ("200", "4xx", "default"),
// carried on the struct so find_response() can match without keeping the map.
Result<Response> OpenApiCompiler::parse_response(std::uint32_t doc_index, std::string_view status, ValueView raw) {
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

/**
 * Lowers one Path Item: template check, path-level parameters, then every
 * operation it defines (the fixed method set, plus 3.2's `query` and
 * additionalOperations).
 *
 * The path template always comes from the enclosing key, even when the item was
 * reached through a $ref, because a reusable Path Item may be mounted at several
 * paths and must report the one it was mounted at. Resolution starts in document
 * 0 because the paths map itself always lives in the root document.
 */
Result<void> OpenApiCompiler::compile_path_item(ValueView path_member, bool is_webhook) {
  const std::string_view path_template = path_member.key();
  if (path_template.empty()) {
    return Error{CoreError::invalid_value, "path template must not be empty"};
  }
  if (!is_webhook && path_template.front() != '/') {
    return Error{CoreError::invalid_value, "path template must start with '/': " + std::string(path_template)};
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

  auto compile_operation = [&](std::string_view method, ValueView op_view) -> Result<void> {
    if (!op_view.is_object()) {
      return Error{CoreError::invalid_type,
                   "operation " + std::string(method) + " on " + path_item.path_template + " must be an object"};
    }

    Operation op;
    op.method = std::string(method);
    op.path_template = path_item.path_template;
    op.source = schema::DocumentRef{path_doc, op_view.index()};

    const ValueView op_id_val = op_view.find("operationId");
    if (op_id_val.valid()) {
      if (!op_id_val.is_string()) {
        return Error{CoreError::invalid_type, "operationId must be a string"};
      }
      const std::string_view op_id = op_id_val.as_string();
      if (op_id.empty()) {
        return Error{CoreError::invalid_value, "operationId must not be empty"};
      }
      // operationId is the spec-level unique lookup key; duplicates would make
      // find_operation(id) ambiguous.
      if (doc_.operation_by_id_.find(op_id) != doc_.operation_by_id_.end()) {
        return Error{CoreError::invalid_value, "duplicate operationId: " + std::string(op_id)};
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

    // Path-level parameters are copied into every operation first; the
    // operation-level loop below then overrides matching (name, in) pairs.
    op.parameters = path_params;
    const ValueView op_params_val = op_view.find("parameters");
    if (op_params_val.valid()) {
      Result<std::vector<Parameter>> op_params = parse_parameters(path_doc, op_params_val);
      if (!op_params) {
        return op_params.error();
      }
      // Operation-level parameters override path-level ones with the same
      // (name, in) pair, as required by OpenAPI.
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

    bool has_query = false;
    bool has_querystring = false;
    for (const Parameter& param : op.parameters) {
      if (param.location == "query") {
        has_query = true;
      } else if (param.location == "querystring") {
        has_querystring = true;
      }
    }
    // 3.2 defines `querystring` as a distinct location; mixing it with the
    // ordinary `query` location on one operation is ambiguous.
    if (has_query && has_querystring) {
      return Error{CoreError::invalid_value,
                   "in: querystring cannot coexist with in: query parameters on the same operation"};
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
        return Error{CoreError::invalid_type, "responses must be an object"};
      }
      // Responses Object keys are status codes, "Nxx" ranges or "default";
      // the key is carried on Response::status even after a $ref resolution.
      op.responses.reserve(responses_val.size());
      for (const ValueView resp_member : responses_val) {
        // Specification extensions (x-*) are allowed on the Responses Object.
        if (resp_member.key().size() >= 2 && resp_member.key()[0] == 'x' && resp_member.key()[1] == '-') {
          continue;
        }
        Result<Response> resp = parse_response(path_doc, resp_member.key(), resp_member);
        if (!resp) {
          return resp.error();
        }
        op.responses.push_back(std::move(resp.value()));
      }
    }

    // Operations live in one flat vector and are referenced by index, not by
    // pointer: pushing to it during a later path would invalidate any pointer.
    // The id map is filled before the push so a failure cannot leave a dangling
    // index behind.
    const std::size_t op_index = doc_.operations_.size();
    if (!op.operation_id.empty()) {
      doc_.operation_by_id_.emplace(op.operation_id, op_index);
    }
    doc_.operations_.push_back(std::move(op));
    path_item.operation_indices.push_back(op_index);
    return Result<void>{};
  };

  for (const char* method : kHttpMethods) {
    const ValueView op_view = path_view.find(method);
    if (!op_view.valid()) {
      continue;
    }
    const Result<void> status = compile_operation(method, op_view);
    if (!status) {
      return status.error();
    }
  }

  if (profile_.allows_query_method) {
    const ValueView query_view = path_view.find("query");
    if (query_view.valid()) {
      const Result<void> status = compile_operation("query", query_view);
      if (!status) {
        return status.error();
      }
    }
  }

  const ValueView additional_ops = path_view.find("additionalOperations");
  if (additional_ops.valid()) {
    if (!profile_.allows_additional_operations) {
      return Error{CoreError::unexpected_field, "additionalOperations is not supported in this OpenAPI version"};
    }
    if (!additional_ops.is_object()) {
      return Error{CoreError::invalid_type, "additionalOperations must be an object"};
    }
    std::vector<std::string> seen_methods;
    seen_methods.reserve(additional_ops.size());
    for (const ValueView member : additional_ops) {
      const std::string_view raw_method = member.key();
      if (raw_method.empty()) {
        return Error{CoreError::invalid_value, "additionalOperations method name must not be empty"};
      }
      std::string lower_method = ascii_lower_string(raw_method);
      if (is_standard_http_method(lower_method)) {
        return Error{CoreError::invalid_value,
                     "additionalOperations must not redefine standard HTTP method: " + std::string(raw_method)};
      }
      if (std::find(seen_methods.begin(), seen_methods.end(), lower_method) != seen_methods.end()) {
        return Error{CoreError::invalid_value, "duplicate method in additionalOperations: " + std::string(raw_method)};
      }
      seen_methods.push_back(std::move(lower_method));
      const Result<void> status = compile_operation(raw_method, member);
      if (!status) {
        return status.error();
      }
    }
  }

  // The path is appended last, once every operation it owns has been recorded, so
  // a failure part-way through leaves no half-built PathItem in the document.
  // A repeated template overwrites the lookup entry while paths_ keeps both
  // entries; JSON objects cannot legally repeat a key, so this is only reachable
  // through an adapter that does not enforce uniqueness. Webhook entries keep
  // their PathItem in a separate table so operation(method, webhook name) works
  // without exposing them as routable request paths.
  if (is_webhook) {
    const std::size_t webhook_index = doc_.webhooks_.size();
    doc_.webhook_by_name_[path_item.path_template] = webhook_index;
    doc_.webhooks_.push_back(std::move(path_item));
    return Result<void>{};
  }
  const std::size_t path_index = doc_.paths_.size();
  doc_.path_by_template_[path_item.path_template] = path_index;
  doc_.paths_.push_back(std::move(path_item));
  return Result<void>{};
}

}  // namespace oascpp::openapi::detail
