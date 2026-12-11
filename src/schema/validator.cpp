#include <cmath>
#include <oascpp/json_pointer.hpp>
#include <oascpp/schema/validator.hpp>
#include <string>
#include <utility>

#include "detail/validation_run.hpp"

namespace oascpp::schema {
namespace detail {

std::size_t utf8_length(std::string_view text) noexcept {
  std::size_t count = 0;
  for (const char character : text) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if ((byte & 0xC0u) != 0x80u) {
      ++count;
    }
  }
  return count;
}

ValidationRun::ValidationRun(const CompiledSchema& schema, const ValidationOptions& options)
    : schema_(schema), options_(options) {}

ValidationResult ValidationRun::execute(SchemaId entry, ValueView instance) {
  if (!schema_.valid()) {
    ValidationError error;
    error.code = ErrorCode::schema_invalid;
    error.message = "compiled schema is invalid";
    result_.add_error(std::move(error));
    return std::move(result_);
  }
  if (!schema_.contains(entry)) {
    ValidationError error;
    error.code = ErrorCode::schema_invalid;
    error.message = "entry schema is not part of this compiled graph";
    result_.add_error(std::move(error));
    return std::move(result_);
  }
  if (!instance.valid()) {
    ValidationError error;
    error.code = ErrorCode::invalid_value;
    error.message = "instance is empty";
    result_.add_error(std::move(error));
    return std::move(result_);
  }
  check(entry, instance, true);
  return std::move(result_);
}

EvaluationResult ValidationRun::execute_evaluate(SchemaId entry, ValueView instance) {
  EvaluationResult evaluation;
  evaluation.validation = execute(entry, instance);
  evaluation.annotations = std::move(annotations_);
  if (options_.output_format == OutputFormat::detailed) {
    evaluation.output = build_output_tree(evaluation.validation, evaluation.annotations);
  }
  return evaluation;
}

bool ValidationRun::collect_annotations() const noexcept {
  return options_.output_format != OutputFormat::flag || schema_.has_unevaluated_keywords();
}

bool ValidationRun::collect_access_annotations() const noexcept {
  return options_.access_mode != AccessMode::none && schema_.has_access_keywords();
}

void ValidationRun::emit(std::string_view keyword, ValueView instance, AnnotationValue value) {
  Annotation annotation;
  annotation.keyword = keyword;
  annotation.instance_index = instance.index();
  if (options_.output_format != OutputFormat::flag) {
    annotation.instance_location = current_instance_location();
    if (!schema_stack_.empty()) {
      annotation.keyword_location = std::string(schema_.schema_path(schema_.node(schema_stack_.back())));
    }
  }
  annotation.value = std::move(value);
  annotations_.push_back(std::move(annotation));
}

void ValidationRun::emit_node_annotations(const SchemaNode& node, ValueView instance) {
  // Full collection keeps every annotation; access-only mode keeps just the two
  // access markers so the enforcement scan has something to look at.
  const bool all = collect_annotations();
  for (std::uint32_t index = 0; index < node.annotations.count; ++index) {
    const AnnotationEntry& entry = schema_.annotation_at(node.annotations, index);
    const std::string_view keyword = schema_.text(entry.key_off, entry.key_len);
    if (!all && keyword != "readOnly" && keyword != "writeOnly") {
      continue;
    }
    emit(keyword, instance, AnnotationValue(entry.value));
  }
}

std::string ValidationRun::current_instance_location() const {
  std::string path;
  for (const LocationToken& token : instance_tokens_) {
    path.push_back('/');
    if (token.is_index) {
      path += std::to_string(token.index);
    } else {
      oascpp::append_escaped_pointer_token(path, token.key);
    }
  }
  return path;
}

bool ValidationRun::check(SchemaId id, ValueView instance, bool record_errors) {
  if (id == no_schema || !instance.valid()) {
    return true;
  }
  if (id >= schema_.size()) {
    add(record_errors, ErrorCode::schema_invalid, "compiled schema reference is out of range");
    return false;
  }
  const std::size_t checkpoint = annotations_.size();
  const SchemaNode& node = schema_.node(id);
  schema_stack_.push_back(id);
  const bool entered_resource = dynamic_scope_.empty() || dynamic_scope_.back() != node.resource_id;
  if (entered_resource) {
    dynamic_scope_.push_back(node.resource_id);
  }
  if (depth_ >= options_.max_depth) {
    add(record_errors, ErrorCode::schema_invalid, "validation nesting is too deep");
    if (entered_resource) {
      dynamic_scope_.pop_back();
    }
    schema_stack_.pop_back();
    annotations_.resize(checkpoint);
    return false;
  }

  // A repeated schema/instance pair on the active path is a recursive cycle.
  const std::pair<SchemaId, std::uint32_t> visit(id, instance.index());
  for (const auto& active : active_) {
    if (active == visit) {
      if (entered_resource) {
        dynamic_scope_.pop_back();
      }
      schema_stack_.pop_back();
      return true;
    }
  }
  active_.push_back(visit);
  ++depth_;

  bool ok = true;
  if ((node.flags & schema_flag_false) != 0) {
    add(record_errors, ErrorCode::invalid_value, "schema is false");
    ok = false;
  } else {
    ok = check_node(node, instance, record_errors);
  }

  --depth_;
  active_.pop_back();
  if (entered_resource) {
    dynamic_scope_.pop_back();
  }
  schema_stack_.pop_back();
  if (!ok) {
    // A failing schema contributes no annotations to its parent.
    annotations_.resize(checkpoint);
  }
  return ok;
}

SchemaId ValidationRun::resolve_dynamic_ref(const SchemaNode& node) const {
  if ((node.flags & schema_flag_dynamic_dispatch) == 0) {
    return node.dynamic_ref;
  }
  const std::string_view anchor = schema_.text(node.dynamic_anchor_off, node.dynamic_anchor_len);
  for (const ResourceId resource_id : dynamic_scope_) {
    if (resource_id >= schema_.resource_count()) {
      continue;
    }
    const SchemaResource& resource = schema_.resource(resource_id);
    for (std::uint32_t index = 0; index < resource.dynamic_anchors.count; ++index) {
      const MemberEntry& entry = schema_.member_at(resource.dynamic_anchors, index);
      if (schema_.key(entry) == anchor) {
        return entry.schema;
      }
    }
  }
  return node.dynamic_ref;
}

ErrorPath ValidationRun::make_schema_path(std::string_view pointer) {
  ErrorPath path;
  std::size_t position = 0;
  while (position < pointer.size()) {
    if (pointer[position] != '/') {
      break;
    }
    const std::size_t start = position + 1;
    const std::size_t end = pointer.find('/', start);
    path.push_key(oascpp::unescape_pointer_token(
        pointer.substr(start, end == std::string_view::npos ? pointer.size() - start : end - start)));
    position = end == std::string_view::npos ? pointer.size() : end;
  }
  return path;
}

bool ValidationRun::check_node(const SchemaNode& node, ValueView instance, bool record_errors) {
  const std::size_t node_checkpoint = annotations_.size();
  bool ok = true;
  if (collect_annotations() || collect_access_annotations()) {
    emit_node_annotations(node, instance);
  }
  if (has_keyword(node.present, Keyword::ref)) {
    ok = check(node.ref, instance, record_errors) && ok;
    if (!schema_.resource_profile(node.resource_id).ref_siblings_apply) {
      return ok;
    }
  }
  if (has_keyword(node.present, Keyword::dynamic_ref)) {
    ok = check(resolve_dynamic_ref(node), instance, record_errors) && ok;
    if (!schema_.resource_profile(node.resource_id).ref_siblings_apply) {
      return ok;
    }
  }

  if (node.types != 0 && !type_matches(node.types, instance)) {
    add(record_errors, ErrorCode::type_mismatch, "type does not match");
    return false;
  }

  ok = check_number(node, instance, record_errors) && ok;
  ok = check_string(node, instance, record_errors) && ok;
  ok = check_array(node, instance, record_errors) && ok;
  ok = check_object(node, instance, record_errors) && ok;
  ok = check_composition(node, instance, record_errors) && ok;
  ok = check_values(node, instance, record_errors) && ok;
  ok = check_unevaluated(node, instance, record_errors, node_checkpoint) && ok;
  return ok;
}

bool ValidationRun::type_matches(std::uint8_t types, ValueView instance) const {
  switch (instance.kind()) {
    case ValueKind::null_value:
      return (types & type_bit_null) != 0;
    case ValueKind::boolean:
      return (types & type_bit_boolean) != 0;
    case ValueKind::object:
      return (types & type_bit_object) != 0;
    case ValueKind::array:
      return (types & type_bit_array) != 0;
    case ValueKind::string:
      return (types & type_bit_string) != 0;
    case ValueKind::integer:
      return (types & (type_bit_integer | type_bit_number)) != 0;
    case ValueKind::real: {
      if ((types & type_bit_number) != 0) {
        return true;
      }
      const double value = instance.as_double();
      return (types & type_bit_integer) != 0 && std::isfinite(value) && std::floor(value) == value;
    }
  }
  return false;
}

}  // namespace detail

Validator::Validator(const CompiledSchema& schema, ValidationOptions options)
    : schema_(schema), options_(std::move(options)) {}

ValidationResult Validator::validate(ValueView instance) const { return validate(schema_.root(), instance); }

ValidationResult Validator::validate(SchemaId entry, ValueView instance) const {
  detail::ValidationRun run(schema_, options_);
  return run.execute(entry, instance);
}

EvaluationResult Validator::evaluate(ValueView instance) const { return evaluate(schema_.root(), instance); }

EvaluationResult Validator::evaluate(SchemaId entry, ValueView instance) const {
  detail::ValidationRun run(schema_, options_);
  return run.execute_evaluate(entry, instance);
}

ValidationResult validate(const CompiledSchema& schema, ValueView instance, const ValidationOptions& options) {
  detail::ValidationRun run(schema, options);
  return run.execute(schema.root(), instance);
}

ValidationResult validate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                          const ValidationOptions& options) {
  detail::ValidationRun run(schema, options);
  return run.execute(entry, instance);
}

EvaluationResult evaluate(const CompiledSchema& schema, ValueView instance, const ValidationOptions& options) {
  detail::ValidationRun run(schema, options);
  return run.execute_evaluate(schema.root(), instance);
}

EvaluationResult evaluate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                          const ValidationOptions& options) {
  detail::ValidationRun run(schema, options);
  return run.execute_evaluate(entry, instance);
}

}  // namespace oascpp::schema
