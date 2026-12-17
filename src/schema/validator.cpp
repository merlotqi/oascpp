/**
 * @file validator.cpp
 * @brief The evaluation core: per-call state, recursion, and annotation log.
 *
 * ValidationRun is created per validate()/evaluate() call and owns every piece
 * of mutable state, so a CompiledSchema is immutable and safe to share across
 * threads. The recursion in check() carries three obligations:
 *
 *  - cycle safety: a (schema, instance) pair already on the active path returns
 *    true without recursing, which is the greatest-fixpoint reading of a
 *    recursive schema (a self-referential $ref cannot fail by itself);
 *  - annotation transactionality: annotations_.size() is snapshotted before a
 *    node and restored when it fails, so a failing branch never contributes
 *    annotations to its parent's unevaluated* bookkeeping;
 *  - bounded depth: options_.max_depth caps recursion before the host stack
 *    does, so a hostile schema reports schema_invalid instead of crashing.
 *
 * The hot path allocates nothing: instance locations are materialised only when
 * an annotation or an error is actually emitted, and the per-call stacks live in
 * inline-capacity SmallVectors.
 */

#include <cmath>
#include <oascpp/json_pointer.hpp>
#include <oascpp/regex/detail/compiled_table.hpp>
#include <oascpp/schema/validator.hpp>
#include <string>
#include <utility>

#include "detail/validation_run.hpp"

namespace oascpp::schema {
namespace detail {

// minLength/maxLength count code points, not bytes, so every byte that is not a
// UTF-8 continuation byte (10xxxxxx) starts a new character. Invalid UTF-8 is not
// rejected here; the instance is counted as well as it can be, matching the
// behaviour of parsers that pass raw bytes through.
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

// Three preconditions are reported as diagnostics instead of being asserted:
// an invalid compiled graph, an entry id from a different graph, and an empty
// instance are all caller mistakes that must not become undefined behaviour.
ValidationResult ValidationRun::execute(SchemaId entry, ValueView instance) {
  if (!schema_.valid()) {
    ValidationError error;
    error.code = oascpp::schema::SchemaError::schema_invalid;
    error.message = "compiled schema is invalid";
    oascpp::detail::ValidationResultAccess::add_error(result_, std::move(error));
    return std::move(result_);
  }
  if (!schema_.contains(entry)) {
    ValidationError error;
    error.code = oascpp::schema::SchemaError::schema_invalid;
    error.message = "entry schema is not part of this compiled graph";
    oascpp::detail::ValidationResultAccess::add_error(result_, std::move(error));
    return std::move(result_);
  }
  if (!instance.valid()) {
    ValidationError error;
    error.code = CoreError::invalid_value;
    error.message = "instance is empty";
    oascpp::detail::ValidationResultAccess::add_error(result_, std::move(error));
    return std::move(result_);
  }
  check(entry, instance, true);
  if (incomplete_count_ != 0) {
    oascpp::detail::ValidationResultAccess::mark_incomplete(result_);
  }
  return std::move(result_);
}

// The annotation log is handed over as-is (it borrows keyword and instance text
// from the schema and the caller's arena, so it cannot be rebuilt later). The
// Standard Output Format tree is derived only for `detailed`; `basic` consumers
// read the flat log directly.
EvaluationResult ValidationRun::execute_evaluate(SchemaId entry, ValueView instance) {
  EvaluationResult evaluation;
  evaluation.validation = execute(entry, instance);
  evaluation.annotations = std::move(annotations_);
  if (options_.output_format == OutputFormat::detailed) {
    evaluation.output = build_output_tree(evaluation.validation, evaluation.annotations);
  }
  return evaluation;
}

// `flag` output normally skips the log entirely. The exception is a graph that
// contains unevaluated* keywords: those are evaluated at runtime from the log, so
// the log has to be collected even though the caller asked for no output.
bool ValidationRun::collect_annotations() const noexcept {
  return options_.output_format != OutputFormat::flag || schema_.has_unevaluated_keywords();
}

bool ValidationRun::collect_access_annotations() const noexcept {
  return options_.access_mode != AccessMode::none && schema_.has_access_keywords();
}

// Locations are the expensive part of an annotation, so they are built here and
// only when the requested output format actually carries them. `instance_index`
// is always recorded: unevaluated* matches annotations by arena index, not by
// location string.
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

/**
 * The single recursive entry point. Every guard runs before anything is pushed,
 * so each early return leaves the three stacks exactly as it found them:
 *
 *  - schema_stack_ feeds error schema paths and keyword locations;
 *  - dynamic_scope_ records the resource chain a $dynamicRef may dispatch over;
 *  - active_ holds the (schema, instance) pairs of the current path only, which
 *    is what makes cycle detection path-local instead of graph-global.
 *
 * A repeated pair means the same schema is being applied to the same instance
 * higher up the stack. Returning true is the greatest-fixpoint reading: a schema
 * that only constrains itself recursively cannot fail on its own, so the
 * recursive occurrence contributes nothing. Real assertions are still evaluated
 * by the outer occurrence, so this never hides a failure.
 */
bool ValidationRun::check(SchemaId id, ValueView instance, bool record_errors) {
  if (id == no_schema || !instance.valid()) {
    return true;
  }
  if (id >= schema_.size()) {
    add(record_errors, oascpp::schema::SchemaError::schema_invalid, "compiled schema reference is out of range");
    return false;
  }
  // Snapshot taken before this node emits anything, so a failure can drop every
  // annotation produced by its whole subtree in one resize(). Annotations from
  // the parent are below this mark and therefore survive.
  const std::size_t checkpoint = annotations_.size();
  const SchemaNode& node = schema_.node(id);
  schema_stack_.push_back(id);
  // Push only on a resource change: consecutive subschemas of the same resource
  // must not each extend the dynamic scope, or $dynamicRef would see duplicates.
  const bool entered_resource = dynamic_scope_.empty() || dynamic_scope_.back() != node.resource_id;
  if (entered_resource) {
    dynamic_scope_.push_back(node.resource_id);
  }
  if (depth_ >= options_.max_depth) {
    add(record_errors, CoreError::max_depth_exceeded, "validation nesting is too deep");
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
      // Nothing has been emitted since `checkpoint` was taken, so unlike the
      // depth-limit branch above, this return needs no rollback; the resize there
      // is a no-op kept for symmetry with the failure path.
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
    add(record_errors, CoreError::invalid_value, "schema is false");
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
    // A failing schema contributes no annotations to its parent: anyOf/oneOf
    // branches are meant to be transactional, and unevaluated* must not see
    // properties claimed by a branch that did not hold.
    annotations_.resize(checkpoint);
  }
  return ok;
}

SchemaId ValidationRun::resolve_dynamic_ref(const SchemaNode& node) const {
  if ((node.flags & schema_flag_dynamic_dispatch) == 0) {
    return node.dynamic_ref;
  }
  const std::string_view anchor = schema_.text(node.dynamic_anchor_off, node.dynamic_anchor_len);
  // The scope stack runs outermost first, which is the order 2020-12 requires
  // for dynamic anchors; the compiled static target is the fallback.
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

// `pointer` is the escaped JSON Pointer the compiler stored for this schema node
// (empty for the root). Splitting on '/' and unescaping each token yields the
// structured form, so callers can either render it or inspect individual keys.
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

/**
 * Applicator order inside one node is fixed and load-bearing:
 *
 *  1. metadata annotations first, so a node always reports its own title/default
 *     even when a later assertion fails and rolls annotations back;
 *  2. $ref / $dynamicRef before everything else, because a draft4/OpenAPI 3.0
 *     $ref replaces its siblings and returns early (`ref_siblings_apply` false);
 *  3. the type gate, which can stop the family checks immediately;
 *  4. number/string/array/object/composition, each of which no-ops when the
 *     instance type does not match, so all four can be called unconditionally;
 *  5. unevaluated* last, since it reads the annotation log this node just built.
 */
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
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::type_mismatch, "type does not match", format_type_mask(node.types),
          std::string(to_string(instance.type())));
    }
    return false;
  }

  ok = check_number(node, instance, record_errors) && ok;
  ok = check_string(node, instance, record_errors) && ok;
  ok = check_array(node, instance, record_errors) && ok;
  bool pattern_properties_unavailable = false;
  ok = check_object(node, instance, record_errors, pattern_properties_unavailable) && ok;
  ok = check_composition(node, instance, record_errors) && ok;
  ok = check_values(node, instance, record_errors) && ok;
  // Must run last: unevaluated* needs every annotation this node's other
  // applicators produced, including successful composition branches.
  ok = check_unevaluated(node, instance, record_errors, node_checkpoint, pattern_properties_unavailable) && ok;
  return ok;
}

PatternMatchResult ValidationRun::evaluate_pattern(RegexId id, std::string_view pattern,
                                                   std::string_view candidate) const {
  if (options_.pattern_evaluator) {
    return options_.pattern_evaluator(pattern, candidate);
  }
  if (options_.pattern_matcher) {
    return options_.pattern_matcher(pattern, candidate) ? PatternMatchResult::matched : PatternMatchResult::not_matched;
  }
  const auto* table = schema_.regex_table_.get();
  const auto* program = table ? table->program(id) : nullptr;
  if (!program) {
    return PatternMatchResult::unavailable;
  }
  return regex::detail::regex_search(*program, candidate) ? PatternMatchResult::matched
                                                          : PatternMatchResult::not_matched;
}

// `integer` is a subset of `number` in JSON Schema, so an integer instance
// satisfies both bits and a `number` constraint always admits integers.
bool ValidationRun::type_matches(std::uint8_t types, ValueView instance) const {
  switch (instance.type()) {
    case ValueType::null_value:
      return (types & type_bit_null) != 0;
    case ValueType::boolean:
      return (types & type_bit_boolean) != 0;
    case ValueType::object:
      return (types & type_bit_object) != 0;
    case ValueType::array:
      return (types & type_bit_array) != 0;
    case ValueType::string:
      return (types & type_bit_string) != 0;
    case ValueType::integer:
      return (types & (type_bit_integer | type_bit_number)) != 0;
    case ValueType::real: {
      if ((types & type_bit_number) != 0) {
        return true;
      }
      // JSON Schema treats an integral real (1.0) as an integer; NaN and
      // infinity never satisfy `integer`.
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
