/**
 * @file validator_unevaluated.cpp
 * @brief unevaluatedProperties and unevaluatedItems, evaluated strictly last.
 *
 * Both keywords are "late": they replay the annotation log of the node's own
 * subtree, starting at `checkpoint` (the log size when check_node began) and
 * filtering by instance index, then apply their schema to whatever no sibling
 * applicator claimed. Two consequences are load-bearing:
 *
 *  - the log must be collected even for `flag` output, which is why the compiler
 *    raises has_unevaluated_keywords_ for any graph that contains these keywords;
 *  - a missing pattern matcher makes the answer unknowable. The run is then
 *    marked incomplete instead of guessing: guessing "uncovered" would report a
 *    false failure, guessing "covered" a false pass.
 */

#include <string_view>
#include <vector>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {
namespace {

// Collects the names an object-applicator annotation says it evaluated.
void append_names(const Annotation& annotation, std::vector<std::string_view>& out) {
  const auto* names = std::get_if<std::vector<std::string_view>>(&annotation.value.data);
  if (names == nullptr) {
    return;
  }
  out.insert(out.end(), names->begin(), names->end());
}

}  // namespace

bool ValidationRun::check_unevaluated(const SchemaNode& node, ValueView instance, bool record_errors,
                                      std::size_t checkpoint, bool pattern_properties_unavailable) {
  bool ok = true;
  ok = check_unevaluated_properties(node, instance, record_errors, checkpoint, pattern_properties_unavailable) && ok;
  ok = check_unevaluated_items(node, instance, record_errors, checkpoint) && ok;
  return ok;
}

bool ValidationRun::check_unevaluated_properties(const SchemaNode& node, ValueView instance, bool record_errors,
                                                 std::size_t checkpoint, bool pattern_properties_unavailable) {
  if (!instance.is_object() || !has_keyword(node.present, Keyword::unevaluated_properties)) {
    return true;
  }
  // Without complete pattern results we cannot tell which properties
  // patternProperties covered, so claiming they are unevaluated would be a false failure.
  if (has_keyword(node.present, Keyword::pattern_properties) && pattern_properties_unavailable) {
    mark_incomplete();
    return true;
  }

  std::vector<std::string_view> evaluated;
  // `checkpoint` marks this node's entry in the annotation log; only
  // annotations from its own subtree may count as evaluated here. Matching is by
  // arena index rather than by location string: it is cheaper, and within one
  // path every node has a unique index, so it is also exact.
  for (std::size_t index = checkpoint; index < annotations_.size(); ++index) {
    const Annotation& annotation = annotations_[index];
    if (annotation.instance_index != instance.index()) {
      continue;
    }
    if (annotation.keyword == "properties" || annotation.keyword == "patternProperties" ||
        annotation.keyword == "additionalProperties" || annotation.keyword == "unevaluatedProperties") {
      append_names(annotation, evaluated);
    }
  }

  bool ok = true;
  std::vector<std::string_view> newly_evaluated;
  for (const ValueView member : instance) {
    const std::string_view name = member.key();
    bool covered = false;
    for (const std::string_view& existing : evaluated) {
      if (existing == name) {
        covered = true;
        break;
      }
    }
    if (covered) {
      continue;
    }
    if ((schema_.node(node.unevaluated_properties).flags & schema_flag_false) != 0) {
      if (record_errors) {
        LocationToken token;
        token.key = name;
        instance_tokens_.push_back(token);
        add(true, oascpp::schema::SchemaError::object_unevaluated_property, "unevaluated property is not allowed",
            "no unevaluated properties", "present");
        instance_tokens_.pop_back();
      }
      ok = false;
    } else {
      ok = check_member(node.unevaluated_properties, member, name, record_errors) && ok;
    }
    newly_evaluated.push_back(name);
  }

  if (collect_annotations() && !newly_evaluated.empty()) {
    emit("unevaluatedProperties", instance, AnnotationValue(std::move(newly_evaluated)));
  }
  return ok;
}

bool ValidationRun::check_unevaluated_items(const SchemaNode& node, ValueView instance, bool record_errors,
                                            std::size_t checkpoint) {
  if (!instance.is_array() || !has_keyword(node.present, Keyword::unevaluated_items)) {
    return true;
  }

  bool all_evaluated = false;
  std::size_t prefix_count = 0;
  std::vector<std::size_t> contains_indices;
  for (std::size_t index = checkpoint; index < annotations_.size(); ++index) {
    const Annotation& annotation = annotations_[index];
    if (annotation.instance_index != instance.index()) {
      continue;
    }
    if (annotation.keyword == "items" || annotation.keyword == "unevaluatedItems") {
      const auto* flag = std::get_if<bool>(&annotation.value.data);
      if (flag != nullptr && *flag) {
        // `items: true` evaluates every position past prefixItems, so there
        // is nothing left for unevaluatedItems to check.
        all_evaluated = true;
      }
    } else if (annotation.keyword == "prefixItems") {
      const auto* count = std::get_if<std::size_t>(&annotation.value.data);
      if (count != nullptr && *count > prefix_count) {
        prefix_count = *count;
      }
    } else if (annotation.keyword == "contains") {
      const auto* indices = std::get_if<std::vector<std::size_t>>(&annotation.value.data);
      if (indices != nullptr) {
        contains_indices.insert(contains_indices.end(), indices->begin(), indices->end());
      }
    }
  }
  if (all_evaluated) {
    return true;
  }

  const std::size_t size = instance.size();
  bool ok = true;
  for (std::size_t index = 0; index < size; ++index) {
    if (index < prefix_count) {
      continue;
    }
    bool covered = false;
    for (const std::size_t matched : contains_indices) {
      if (matched == index) {
        covered = true;
        break;
      }
    }
    if (covered) {
      continue;
    }
    if ((schema_.node(node.unevaluated_items).flags & schema_flag_false) != 0) {
      if (record_errors) {
        LocationToken token;
        token.index = index;
        token.is_index = true;
        instance_tokens_.push_back(token);
        add(true, oascpp::schema::SchemaError::array_unevaluated_item, "unevaluated item is not allowed",
            "no unevaluated items", "present");
        instance_tokens_.pop_back();
      }
      ok = false;
    } else {
      ok = check_element(node.unevaluated_items, instance.at(index), index, record_errors) && ok;
    }
  }

  if (collect_annotations()) {
    emit("unevaluatedItems", instance, AnnotationValue(true));
  }
  return ok;
}

}  // namespace detail
}  // namespace oascpp::schema
