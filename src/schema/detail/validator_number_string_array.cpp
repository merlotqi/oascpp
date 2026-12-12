/**
 * @file validator_number_string_array.cpp
 * @brief Assertions for numbers, strings and arrays.
 *
 * Each function returns true immediately when the instance kind does not match,
 * so check_node() calls all of them unconditionally and lets the type gate do the
 * filtering. That keeps the applicator order in one place instead of duplicating
 * a kind switch at every call site.
 *
 * Two choices are deliberate. uniqueItems compares pairwise, in quadratic time,
 * because JSON equality includes numeric cross-kind equality (1 == 1.0), which a
 * hash set would not preserve. `format` is asserted only when the caller asks for
 * it or the resource enables the assertion vocabulary; otherwise it is an
 * annotation, and a missing checker marks the run incomplete rather than passing.
 */

#include <algorithm>
#include <vector>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {

bool ValidationRun::check_number(const SchemaNode& node, ValueView instance, bool record_errors) {
  if (!instance.is_number()) {
    return true;
  }
  const NumberView value = instance.as_number();
  // Every bound reduces to one ordering comparison. Note the asymmetry: inclusive
  // bounds only fail on a definite violation, while exclusive bounds require a
  // definite pass. A NaN (reachable only from a host value, never from JSON)
  // therefore fails every exclusive bound and passes every inclusive one.
  const auto compare = [&value](const NumberView& bound) { return oascpp::detail::compare_numbers(value, bound); };
  bool ok = true;
  if (has_keyword(node.present, Keyword::minimum) && compare(node.minimum) == oascpp::detail::NumberOrder::less) {
    add(record_errors, ErrorCode::numeric_minimum, "value is below the minimum");
    ok = false;
  }
  if (has_keyword(node.present, Keyword::maximum) && compare(node.maximum) == oascpp::detail::NumberOrder::greater) {
    add(record_errors, ErrorCode::numeric_maximum, "value is above the maximum");
    ok = false;
  }
  if (has_keyword(node.present, Keyword::exclusive_minimum) &&
      compare(node.exclusive_minimum) != oascpp::detail::NumberOrder::greater) {
    add(record_errors, ErrorCode::numeric_exclusive_minimum, "value is not above the exclusive minimum");
    ok = false;
  }
  if (has_keyword(node.present, Keyword::exclusive_maximum) &&
      compare(node.exclusive_maximum) != oascpp::detail::NumberOrder::less) {
    add(record_errors, ErrorCode::numeric_exclusive_maximum, "value is not below the exclusive maximum");
    ok = false;
  }
  if (has_keyword(node.present, Keyword::multiple_of) && !is_multiple_of(value, node.multiple_of)) {
    add(record_errors, ErrorCode::numeric_multiple_of, "value is not a multiple");
    ok = false;
  }
  return ok;
}

bool ValidationRun::check_string(const SchemaNode& node, ValueView instance, bool record_errors) {
  if (!instance.is_string()) {
    return true;
  }
  const std::string_view value = instance.as_string();
  bool ok = true;
  if (has_keyword(node.present, Keyword::min_length) || has_keyword(node.present, Keyword::max_length)) {
    const std::size_t length = utf8_length(value);
    if (has_keyword(node.present, Keyword::min_length) && length < node.min_length) {
      add(record_errors, ErrorCode::string_min_length, "string is too short");
      ok = false;
    }
    if (has_keyword(node.present, Keyword::max_length) && length > node.max_length) {
      add(record_errors, ErrorCode::string_max_length, "string is too long");
      ok = false;
    }
  }
  if (has_keyword(node.present, Keyword::pattern)) {
    if (options_.pattern_matcher) {
      if (!options_.pattern_matcher(schema_.text(node.pattern_off, node.pattern_len), value)) {
        add(record_errors, ErrorCode::string_pattern, "string does not match the pattern");
        ok = false;
      }
    } else {
      result_.mark_incomplete();
    }
  }
  if (has_keyword(node.present, Keyword::format)) {
    // 2020-12 makes `format` an annotation unless the dialect enables the
    // format-assertion vocabulary or the caller asks for assertions.
    const bool assert_format =
        options_.format_assertion || (schema_.resource_vocabularies(node.resource_id) & vocab_format_assertion) != 0;
    if (assert_format) {
      if (options_.format_checker) {
        if (!options_.format_checker(schema_.text(node.format_off, node.format_len), value)) {
          add(record_errors, ErrorCode::string_format, "string does not match the format");
          ok = false;
        }
      } else {
        result_.mark_incomplete();
      }
    }
    if (collect_annotations()) {
      emit("format", instance, AnnotationValue(true));
    }
  }
  return ok;
}

bool ValidationRun::check_array(const SchemaNode& node, ValueView instance, bool record_errors) {
  if (!instance.is_array()) {
    return true;
  }
  const bool collecting = collect_annotations();
  const std::size_t size = instance.size();
  bool ok = true;
  if (has_keyword(node.present, Keyword::min_items) && size < node.min_items) {
    add(record_errors, ErrorCode::array_min_items, "array has too few items");
    ok = false;
  }
  if (has_keyword(node.present, Keyword::max_items) && size > node.max_items) {
    add(record_errors, ErrorCode::array_max_items, "array has too many items");
    ok = false;
  }
  if (has_keyword(node.present, Keyword::unique_items)) {
    // Quadratic pairwise comparison is intentional: JSON equality includes
    // numeric cross-kind equality, which a hash-based set would not preserve.
    for (std::size_t left = 0; left < size && ok; ++left) {
      for (std::size_t right = left + 1; right < size; ++right) {
        if (deep_equal(instance.at(left), instance.at(right))) {
          add(record_errors, ErrorCode::array_unique_items, "array items are not unique");
          ok = false;
          break;
        }
      }
    }
  }

  const std::uint32_t prefix_count = has_keyword(node.present, Keyword::prefix_items) ? node.prefix_items.count : 0;
  if (has_keyword(node.present, Keyword::prefix_items)) {
    const std::size_t limit = std::min<std::size_t>(prefix_count, size);
    for (std::size_t index = 0; index < limit; ++index) {
      ok = check_element(schema_.subschema_at(node.prefix_items, static_cast<std::uint32_t>(index)), instance.at(index),
                         index, record_errors) &&
           ok;
    }
    if (collecting && limit != 0) {
      emit("prefixItems", instance, AnnotationValue(static_cast<std::size_t>(limit)));
    }
  }
  if (has_keyword(node.present, Keyword::items)) {
    // Start at prefix_count, not at the number of elements actually checked:
    // `items` applies to positions beyond the prefix in either case.
    for (std::size_t index = prefix_count; index < size; ++index) {
      ok = check_element(node.items, instance.at(index), index, record_errors) && ok;
    }
    if (collecting) {
      emit("items", instance, AnnotationValue(true));
    }
  }
  if (has_keyword(node.present, Keyword::contains)) {
    std::size_t matches = 0;
    std::vector<std::size_t> matched_indices;
    for (std::size_t index = 0; index < size; ++index) {
      // Annotations produced inside `contains` are not visible to
      // unevaluatedItems; only the matched indices are.
      const std::size_t contains_checkpoint = annotations_.size();
      if (check(node.contains, instance.at(index), false)) {
        ++matches;
        matched_indices.push_back(index);
      }
      annotations_.resize(contains_checkpoint);
    }
    // `contains` requires at least one match unless minContains overrides it;
    // minContains alone does not imply a contains keyword exists.
    const std::size_t minimum = has_keyword(node.present, Keyword::min_contains) ? node.min_contains : 1;
    if (matches < minimum) {
      add(record_errors, ErrorCode::array_contains, "array contains too few matching items");
      ok = false;
    }
    if (has_keyword(node.present, Keyword::max_contains) && matches > node.max_contains) {
      add(record_errors, ErrorCode::array_contains, "array contains too many matching items");
      ok = false;
    }
    if (collecting && !matched_indices.empty()) {
      emit("contains", instance, AnnotationValue(std::move(matched_indices)));
    }
  }
  return ok;
}

}  // namespace detail
}  // namespace oascpp::schema
