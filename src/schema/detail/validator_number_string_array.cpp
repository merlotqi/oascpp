/**
 * @file validator_number_string_array.cpp
 * @brief Assertions for numbers, strings and arrays.
 *
 * Each function returns true immediately when the instance type does not match,
 * so check_node() calls all of them unconditionally and lets the type gate do the
 * filtering. That keeps the applicator order in one place instead of duplicating
 * a type switch at every call site.
 *
 * Two choices are deliberate. uniqueItems uses pairwise comparison for small
 * arrays (<= 16 items, zero heap allocations) and switches to a canonical
 * structural hash table for larger arrays, normalizing numbers so cross-type
 * equality (1 == 1.0, -0.0 == 0) hashes identically and resolving collisions
 * via deep_equal. `format` is asserted only when the caller asks for
 * it or the resource enables the assertion vocabulary; otherwise it is an
 * annotation, and a missing checker marks the run incomplete rather than passing.
 */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <unordered_set>
#include <vector>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {
namespace {

constexpr std::uint64_t mix64(std::uint64_t x) noexcept {
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ULL;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebULL;
  x ^= x >> 31;
  return x;
}

std::uint64_t hash_number(NumberView n) noexcept {
  // Canonicalize so that any two numbers for which compare_numbers == equal
  // produce the exact same hash (e.g., 1, 1u, 1.0; 0, -0.0; -5, -5.0).
  constexpr std::uint64_t kTagUnsigned = 0x1000000000000001ULL;
  constexpr std::uint64_t kTagSigned = 0x2000000000000002ULL;
  constexpr std::uint64_t kTagReal = 0x3000000000000003ULL;

  if (n.is_integer) {
    if (n.is_unsigned) {
      return mix64(kTagUnsigned ^ mix64(n.as_unsigned));
    }
    if (n.as_signed >= 0) {
      return mix64(kTagUnsigned ^ mix64(static_cast<std::uint64_t>(n.as_signed)));
    }
    return mix64(kTagSigned ^ mix64(static_cast<std::uint64_t>(n.as_signed)));
  }

  const double d = n.as_real;
  if (std::isfinite(d) && std::floor(d) == d) {
    if (d == 0.0) {
      return mix64(kTagUnsigned ^ mix64(0ULL));
    }
    if (d > 0.0 && d < 0x1p64) {
      return mix64(kTagUnsigned ^ mix64(static_cast<std::uint64_t>(d)));
    }
    if (d < 0.0 && d >= -0x1p63) {
      const std::int64_t s = (d == -0x1p63) ? std::numeric_limits<std::int64_t>::min() : static_cast<std::int64_t>(d);
      return mix64(kTagSigned ^ mix64(static_cast<std::uint64_t>(s)));
    }
  }
  const double canonical = (d == 0.0) ? 0.0 : d;
  std::uint64_t bits = 0;
  std::memcpy(&bits, &canonical, sizeof(bits));
  return mix64(kTagReal ^ mix64(bits));
}

std::uint64_t hash_value(ValueView v, std::size_t depth) noexcept {
  constexpr std::size_t kMaxHashDepth = 8;
  constexpr std::size_t kMaxHashedChildren = 64;

  if (!v.valid()) {
    return 0;
  }
  switch (v.type()) {
    case ValueType::null_value:
      return 0x9e3779b97f4a7c15ULL;
    case ValueType::boolean:
      return v.as_boolean() ? 0x517cc1b727220a95ULL : 0x2545f4914f6cdd1dULL;
    case ValueType::integer:
    case ValueType::real:
      return hash_number(v.as_number());
    case ValueType::string:
      return mix64(0x4000000000000004ULL ^ static_cast<std::uint64_t>(std::hash<std::string_view>{}(v.as_string())));
    case ValueType::array: {
      std::uint64_t h = mix64(0x5000000000000005ULL ^ static_cast<std::uint64_t>(v.size()));
      if (depth < kMaxHashDepth) {
        const std::size_t limit = std::min(v.size(), kMaxHashedChildren);
        for (std::size_t i = 0; i < limit; ++i) {
          h = mix64(h ^ hash_value(v.at(i), depth + 1));
        }
      }
      return h;
    }
    case ValueType::object: {
      std::uint64_t h = mix64(0x6000000000000006ULL ^ static_cast<std::uint64_t>(v.size()));
      if (depth < kMaxHashDepth && v.size() <= kMaxHashedChildren) {
        // Commutative sum so object member order never changes the hash.
        std::uint64_t members_sum = 0;
        for (const ValueView member : v) {
          const std::uint64_t kh = static_cast<std::uint64_t>(std::hash<std::string_view>{}(member.key()));
          const std::uint64_t vh = hash_value(member, depth + 1);
          members_sum += mix64(kh ^ mix64(vh));
        }
        h = mix64(h ^ members_sum);
      }
      return h;
    }
  }
  return 0;
}

struct UniqueItemHash {
  std::size_t operator()(const ValueView& v) const noexcept { return static_cast<std::size_t>(hash_value(v, 0)); }
};

struct UniqueItemEqual {
  bool operator()(const ValueView& lhs, const ValueView& rhs) const noexcept { return deep_equal(lhs, rhs); }
};

}  // namespace

bool ValidationRun::check_format(const SchemaNode& node, ValueView instance, bool record_errors) {
  if (!has_keyword(node.present, Keyword::format)) {
    return true;
  }
  const bool assert_format =
      options_.format_assertion || (schema_.resource_vocabularies(node.resource_id) & vocab_format_assertion) != 0;
  if (!assert_format) {
    return true;
  }

  const std::string_view format = schema_.text(node.format_off, node.format_len);
  FormatResult result = FormatResult::unsupported;
  if (options_.format_evaluator) {
    result = options_.format_evaluator(format, instance);
  } else if (options_.format_checker && instance.is_string()) {
    result = options_.format_checker(format, instance.as_string()) ? FormatResult::valid : FormatResult::invalid;
  } else {
    mark_incomplete();
    return true;
  }

  if (result == FormatResult::invalid) {
    add(record_errors, oascpp::schema::SchemaError::string_format, "value does not match the format");
    return false;
  }
  if (result == FormatResult::unsupported) {
    mark_incomplete();
  }
  return true;
}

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
  bool ok = check_format(node, instance, record_errors);
  if (has_keyword(node.present, Keyword::minimum) && compare(node.minimum) == oascpp::detail::NumberOrder::less) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::numeric_minimum, "value is below the minimum",
          ">= " + format_number(node.minimum), format_number(value));
    }
    ok = false;
  }
  if (has_keyword(node.present, Keyword::maximum) && compare(node.maximum) == oascpp::detail::NumberOrder::greater) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::numeric_maximum, "value is above the maximum",
          "<= " + format_number(node.maximum), format_number(value));
    }
    ok = false;
  }
  if (has_keyword(node.present, Keyword::exclusive_minimum) &&
      compare(node.exclusive_minimum) != oascpp::detail::NumberOrder::greater) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::numeric_exclusive_minimum, "value is not above the exclusive minimum",
          "> " + format_number(node.exclusive_minimum), format_number(value));
    }
    ok = false;
  }
  if (has_keyword(node.present, Keyword::exclusive_maximum) &&
      compare(node.exclusive_maximum) != oascpp::detail::NumberOrder::less) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::numeric_exclusive_maximum, "value is not below the exclusive maximum",
          "< " + format_number(node.exclusive_maximum), format_number(value));
    }
    ok = false;
  }
  if (has_keyword(node.present, Keyword::multiple_of) && !is_multiple_of(value, node.multiple_of)) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::numeric_multiple_of, "value is not a multiple",
          "multiple of " + format_number(node.multiple_of), format_number(value));
    }
    ok = false;
  }
  return ok;
}

bool ValidationRun::check_string(const SchemaNode& node, ValueView instance, bool record_errors) {
  if (!instance.is_string()) {
    return true;
  }
  const std::string_view value = instance.as_string();
  bool ok = check_format(node, instance, record_errors);
  if (has_keyword(node.present, Keyword::min_length) || has_keyword(node.present, Keyword::max_length)) {
    const std::size_t length = utf8_length(value);
    if (has_keyword(node.present, Keyword::min_length) && length < node.min_length) {
      if (record_errors) {
        add(true, oascpp::schema::SchemaError::string_min_length, "string is too short",
            "length >= " + std::to_string(node.min_length), std::to_string(length));
      }
      ok = false;
    }
    if (has_keyword(node.present, Keyword::max_length) && length > node.max_length) {
      if (record_errors) {
        add(true, oascpp::schema::SchemaError::string_max_length, "string is too long",
            "length <= " + std::to_string(node.max_length), std::to_string(length));
      }
      ok = false;
    }
  }
  if (has_keyword(node.present, Keyword::pattern)) {
    const PatternMatchResult result =
        evaluate_pattern(node.pattern_id, schema_.text(node.pattern_off, node.pattern_len), value);
    if (result == PatternMatchResult::not_matched) {
      add(record_errors, oascpp::schema::SchemaError::string_pattern, "string does not match the pattern");
      ok = false;
    } else if (result == PatternMatchResult::unavailable) {
      mark_incomplete();
    }
  }
  if (has_keyword(node.present, Keyword::format) && collect_annotations()) {
    emit("format", instance, AnnotationValue(true));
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
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::array_min_items, "array has too few items",
          "items >= " + std::to_string(node.min_items), std::to_string(size));
    }
    ok = false;
  }
  if (has_keyword(node.present, Keyword::max_items) && size > node.max_items) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::array_max_items, "array has too many items",
          "items <= " + std::to_string(node.max_items), std::to_string(size));
    }
    ok = false;
  }
  if (has_keyword(node.present, Keyword::unique_items) && size > 1) {
    if (size <= 16) {
      for (std::size_t left = 0; left < size && ok; ++left) {
        for (std::size_t right = left + 1; right < size; ++right) {
          if (deep_equal(instance.at(left), instance.at(right))) {
            add(record_errors, oascpp::schema::SchemaError::array_unique_items, "array items are not unique");
            ok = false;
            break;
          }
        }
      }
    } else {
      std::unordered_set<ValueView, UniqueItemHash, UniqueItemEqual> seen;
      seen.reserve(size);
      for (std::size_t index = 0; index < size; ++index) {
        if (!seen.insert(instance.at(index)).second) {
          add(record_errors, oascpp::schema::SchemaError::array_unique_items, "array items are not unique");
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
    const std::size_t incomplete_before = incomplete_count_;
    std::size_t matches = 0;
    std::size_t indeterminate = 0;
    std::vector<std::size_t> matched_indices;
    for (std::size_t index = 0; index < size; ++index) {
      // Annotations produced inside `contains` are not visible to
      // unevaluatedItems; only the matched indices are.
      const std::size_t contains_checkpoint = annotations_.size();
      const std::size_t branch_incomplete_before = incomplete_count_;
      const bool matched = check(node.contains, instance.at(index), false);
      const bool branch_incomplete = incomplete_count_ != branch_incomplete_before;
      annotations_.resize(contains_checkpoint);
      if (matched && !branch_incomplete) {
        ++matches;
        matched_indices.push_back(index);
      } else if (matched) {
        ++indeterminate;
      } else {
        incomplete_count_ = branch_incomplete_before;
      }
    }
    incomplete_count_ = incomplete_before;
    // `contains` requires at least one match unless minContains overrides it;
    // minContains alone does not imply a contains keyword exists.
    const std::size_t minimum = has_keyword(node.present, Keyword::min_contains) ? node.min_contains : 1;
    if (matches < minimum) {
      if (matches + indeterminate >= minimum) {
        incomplete_count_ = incomplete_before + 1;
      } else {
        add(record_errors, oascpp::schema::SchemaError::array_contains, "array contains too few matching items", {},
            {}, has_keyword(node.present, Keyword::min_contains) ? std::string_view("minContains")
                                                                 : std::string_view("contains"));
        ok = false;
      }
    }
    if (has_keyword(node.present, Keyword::max_contains)) {
      if (matches > node.max_contains) {
        add(record_errors, oascpp::schema::SchemaError::array_contains, "array contains too many matching items", {},
            {}, "maxContains");
        ok = false;
      } else if (matches + indeterminate > node.max_contains) {
        incomplete_count_ = incomplete_before + 1;
      }
    }
    if (collecting && !matched_indices.empty()) {
      emit("contains", instance, AnnotationValue(std::move(matched_indices)));
    }
  }
  return ok;
}

}  // namespace detail
}  // namespace oascpp::schema
