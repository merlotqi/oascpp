/**
 * @file validator_helpers.cpp
 * @brief Shared plumbing: member/element recursion, error construction, and the
 *        numeric predicates that need more care than a plain comparison.
 *
 * check_member() and check_element() are the only two places that push onto
 * instance_tokens_, and both pop before returning, so that stack is always an
 * exact picture of the current instance location and can be replayed into an
 * ErrorPath without any bookkeeping.
 *
 * Error construction is deliberately cold. Paths are materialised token by token
 * only when an error is actually recorded, and options_.max_errors caps storage
 * without ever changing the verdict: a capped run is still invalid.
 */

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <oascpp/document_builder.hpp>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {
namespace {

std::string_view keyword_for_error(std::error_code code) noexcept {
  if (&code.category() != &schema_error_category()) {
    return {};
  }
  switch (static_cast<SchemaError>(code.value())) {
    case SchemaError::type_mismatch:
      return "type";
    case SchemaError::enum_mismatch:
      return "enum";
    case SchemaError::const_mismatch:
      return "const";
    case SchemaError::numeric_minimum:
      return "minimum";
    case SchemaError::numeric_maximum:
      return "maximum";
    case SchemaError::numeric_exclusive_minimum:
      return "exclusiveMinimum";
    case SchemaError::numeric_exclusive_maximum:
      return "exclusiveMaximum";
    case SchemaError::numeric_multiple_of:
      return "multipleOf";
    case SchemaError::string_min_length:
      return "minLength";
    case SchemaError::string_max_length:
      return "maxLength";
    case SchemaError::string_pattern:
      return "pattern";
    case SchemaError::string_format:
      return "format";
    case SchemaError::array_min_items:
      return "minItems";
    case SchemaError::array_max_items:
      return "maxItems";
    case SchemaError::array_unique_items:
      return "uniqueItems";
    case SchemaError::array_contains:
      return "contains";
    case SchemaError::array_unevaluated_item:
      return "unevaluatedItems";
    case SchemaError::object_min_properties:
      return "minProperties";
    case SchemaError::object_max_properties:
      return "maxProperties";
    case SchemaError::object_required:
      return "required";
    case SchemaError::object_additional_property:
      return "additionalProperties";
    case SchemaError::object_property_names:
      return "propertyNames";
    case SchemaError::object_dependent_required:
      return "dependentRequired";
    case SchemaError::object_unevaluated_property:
      return "unevaluatedProperties";
    case SchemaError::object_read_only_property:
      return "readOnly";
    case SchemaError::object_write_only_property:
      return "writeOnly";
    case SchemaError::composition_all_of:
      return "allOf";
    case SchemaError::composition_any_of:
      return "anyOf";
    case SchemaError::composition_one_of:
      return "oneOf";
    case SchemaError::composition_not:
      return "not";
    case SchemaError::composition_if_then_else:
      return "if";
    default:
      return {};
  }
}

}  // namespace

std::string format_number(NumberView number) {
  if (number.is_integer) {
    if (number.is_unsigned) {
      return std::to_string(number.as_unsigned);
    }
    return std::to_string(number.as_signed);
  }
  char buffer[64];
  const int written = std::snprintf(buffer, sizeof(buffer), "%.15g", number.as_real);
  if (written <= 0) {
    return "0";
  }
  const std::size_t length =
      static_cast<std::size_t>(written) < sizeof(buffer) ? static_cast<std::size_t>(written) : sizeof(buffer) - 1;
  return std::string(buffer, length);
}

std::string format_type_mask(std::uint8_t types) {
  std::string out;
  const auto append = [&out](std::string_view name) {
    if (!out.empty()) {
      out.append(" | ");
    }
    out.append(name.data(), name.size());
  };
  if ((types & type_bit_null) != 0) {
    append("null");
  }
  if ((types & type_bit_boolean) != 0) {
    append("boolean");
  }
  if ((types & type_bit_object) != 0) {
    append("object");
  }
  if ((types & type_bit_array) != 0) {
    append("array");
  }
  if ((types & type_bit_number) != 0) {
    append("number");
  }
  if ((types & type_bit_string) != 0) {
    append("string");
  }
  if ((types & type_bit_integer) != 0) {
    append("integer");
  }
  return out;
}

[[nodiscard]] SchemaId ValidationRun::find_property(const SchemaRun& run, std::string_view key) const {
  // The compiler sorts `properties` with more than one entry; a linear scan
  // is cheaper for small maps and avoids the binary-search branch there.
  if (run.count <= 8) {
    for (std::uint32_t index = 0; index < run.count; ++index) {
      const MemberEntry& entry = schema_.member_at(run, index);
      if (schema_.key(entry) == key) {
        return entry.schema;
      }
    }
    return no_schema;
  }
  std::uint32_t low = 0;
  std::uint32_t high = run.count;
  while (low < high) {
    const std::uint32_t mid = low + (high - low) / 2;
    const MemberEntry& entry = schema_.member_at(run, mid);
    const std::string_view entry_key = schema_.key(entry);
    if (entry_key == key) {
      return entry.schema;
    }
    if (entry_key < key) {
      low = mid + 1;
    } else {
      high = mid;
    }
  }
  return no_schema;
}

bool ValidationRun::check_member(SchemaId id, ValueView value, std::string_view name, bool record_errors) {
  LocationToken token;
  token.key = name;
  instance_tokens_.push_back(token);
  const std::size_t member_checkpoint = annotations_.size();
  bool ok = check(id, value, record_errors);
  // Access enforcement only looks at the annotations this member produced (the
  // window from member_checkpoint), and only when the member itself validated:
  // reporting "read-only property present" for an already-invalid member would
  // bury the real error.
  if (ok && collect_access_annotations()) {
    const bool request = options_.access_mode == AccessMode::request;
    const std::string_view keyword = request ? "readOnly" : "writeOnly";
    for (std::size_t index = member_checkpoint; index < annotations_.size(); ++index) {
      const Annotation& annotation = annotations_[index];
      if (annotation.keyword != keyword || annotation.instance_index != value.index()) {
        continue;
      }
      const ValueView marker = schema_.value_view(std::get<DocumentRef>(annotation.value.data));
      if (!marker.is_boolean() || !marker.as_boolean()) {
        continue;
      }
      // The member's schema has already been popped by check(); push it back so
      // the diagnostic's schema path points at the property's readOnly/writeOnly
      // keyword rather than the parent object.
      schema_stack_.push_back(id);
      add(record_errors,
          request ? oascpp::schema::SchemaError::object_read_only_property
                  : oascpp::schema::SchemaError::object_write_only_property,
          request ? "read-only property is not allowed in a request"
                  : "write-only property is not allowed in a response");
      schema_stack_.pop_back();
      ok = false;
      break;
    }
  }
  instance_tokens_.pop_back();
  return ok;
}

bool ValidationRun::check_element(SchemaId id, ValueView value, std::size_t index, bool record_errors) {
  LocationToken token;
  token.index = index;
  token.is_index = true;
  instance_tokens_.push_back(token);
  const bool ok = check(id, value, record_errors);
  instance_tokens_.pop_back();
  return ok;
}

// propertyNames validates a name as a string instance. Building a scratch arena
// keeps that validation on the same code path as any other instance, at the cost
// of one small arena per checked name: this is the only allocation on an
// otherwise allocation-free hot path, and only propertyNames pays for it. The
// arena is owned by the run because the view is passed down the recursion.
[[nodiscard]] ValueView ValidationRun::make_string_view(std::string_view text) {
  // propertyNames validates a name as a string instance. Building a scratch
  // arena keeps that validation on the same code path as any other instance.
  std::unique_ptr<ParsedDocument> document(new ParsedDocument());
  DocumentBuilder builder;
  static_cast<void>(builder.make_string(text));
  *document = builder.finish();
  scratch_.push_back(std::move(document));
  return scratch_.back()->root();
}

// `divisor` is already known to be strictly positive: the compiler rejects a
// non-positive multipleOf. The function still re-checks because it is also
// reachable from callers that build NumberView directly.
[[nodiscard]] bool ValidationRun::is_multiple_of(NumberView value, NumberView divisor) const {
  const oascpp::detail::NumberOrder divisor_order = oascpp::detail::compare_numbers(divisor, NumberView{});
  if (divisor_order != oascpp::detail::NumberOrder::greater) {
    return false;
  }

  if (value.is_integer && divisor.is_integer) {
    std::uint64_t divisor_magnitude = 0;
    if (divisor.is_unsigned) {
      divisor_magnitude = divisor.as_unsigned;
    } else {
      if (divisor.as_signed <= 0) {
        return false;
      }
      divisor_magnitude = static_cast<std::uint64_t>(divisor.as_signed);
    }

    std::uint64_t value_magnitude = 0;
    if (value.is_unsigned) {
      value_magnitude = value.as_unsigned;
    } else if (value.as_signed < 0) {
      // Negating int64_min directly overflows; -(x + 1) keeps the intermediate
      // in range, then adding 1 after the cast yields the correct magnitude.
      value_magnitude = static_cast<std::uint64_t>(-(value.as_signed + 1)) + 1;
    } else {
      value_magnitude = static_cast<std::uint64_t>(value.as_signed);
    }
    return divisor_magnitude != 0 && value_magnitude % divisor_magnitude == 0;
  }

  const double numeric_value = value.as_real;
  const double numeric_divisor = divisor.as_real;
  if (!std::isfinite(numeric_value) || !std::isfinite(numeric_divisor)) {
    return false;
  }
  // std::fmod is exact in IEEE-754 binary64 (no rounding error). When the
  // divisor is an exact integer (e.g., 3 or 7), use exact remainder so large
  // reals like 1e16 or 1e20 are never accepted by a scaled quotient tolerance.
  if (std::floor(numeric_divisor) == numeric_divisor) {
    return std::fmod(numeric_value, numeric_divisor) == 0.0;
  }
  // Any integer value is an exact multiple of a unit fraction 1/k (e.g., 1e-8,
  // 0.0001, 0.5). Checking the reciprocal avoids losing sub-divisor resolution
  // when a large integer (e.g., 12391239123) is paired with a tiny divisor.
  if ((value.is_integer || std::floor(numeric_value) == numeric_value) && numeric_divisor < 1.0) {
    const double inv = 1.0 / numeric_divisor;
    if (std::isfinite(inv) && inv < 0x1p52) {
      const double nearest_inv = std::round(inv);
      if (nearest_inv >= 2.0 &&
          std::fabs(numeric_divisor * nearest_inv - 1.0) <= 4.0 * std::numeric_limits<double>::epsilon()) {
        return true;
      }
    }
  }
  const double abs_value = std::fabs(numeric_value);
  const double remainder = std::fmod(abs_value, numeric_divisor);
  if (remainder == 0.0) {
    return true;
  }
  const double tolerance = 4.0 * std::numeric_limits<double>::epsilon() * std::max(abs_value, numeric_divisor);
  // Once the floating-point rounding tolerance reaches half the divisor,
  // binary64 no longer has sub-divisor resolution at this magnitude; fall back
  // to the exact remainder check already performed above.
  if (tolerance >= 0.5 * numeric_divisor) {
    return false;
  }
  const double distance = std::min(remainder, numeric_divisor - remainder);
  return distance <= tolerance;
}

void ValidationRun::add(bool record_errors, std::error_code code, const char* message, std::string expected,
                        std::string actual, std::string_view keyword_override) {
  if (!record_errors) {
    return;
  }
  oascpp::detail::ValidationResultAccess::mark_invalid(result_);
  // max_errors caps stored diagnostics, not validation status: skipping the
  // stored error here must not turn a failing instance into a pass.
  if (result_.error_count() >= options_.max_errors) {
    return;
  }
  ValidationError error;
  error.code = code;
  const std::string_view keyword = keyword_override.empty() ? keyword_for_error(code) : keyword_override;
  if (!keyword.empty()) {
    error.keyword.assign(keyword.data(), keyword.size());
  }
  error.message = message;
  error.expected = std::move(expected);
  error.actual = std::move(actual);
  for (const LocationToken& token : instance_tokens_) {
    if (token.is_index) {
      error.instance_path.push_index(token.index);
    } else {
      error.instance_path.push_key(token.key);
    }
  }
  if (!schema_stack_.empty()) {
    const SchemaNode& current_node = schema_.node(schema_stack_.back());
    error.schema_path = make_schema_path(schema_.schema_path(current_node));
    if (!keyword.empty()) {
      error.schema_path.push_key(keyword);
    }
  }
  oascpp::detail::ValidationResultAccess::add_error(result_, std::move(error));
}

}  // namespace detail
}  // namespace oascpp::schema
