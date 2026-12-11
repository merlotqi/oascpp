#include <algorithm>
#include <cmath>
#include <limits>
#include <oascpp/document_builder.hpp>
#include <variant>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {
namespace {

std::string_view keyword_for_error(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::type_mismatch:
      return "type";
    case ErrorCode::enum_mismatch:
      return "enum";
    case ErrorCode::const_mismatch:
      return "const";
    case ErrorCode::numeric_minimum:
      return "minimum";
    case ErrorCode::numeric_maximum:
      return "maximum";
    case ErrorCode::numeric_exclusive_minimum:
      return "exclusiveMinimum";
    case ErrorCode::numeric_exclusive_maximum:
      return "exclusiveMaximum";
    case ErrorCode::numeric_multiple_of:
      return "multipleOf";
    case ErrorCode::string_min_length:
      return "minLength";
    case ErrorCode::string_max_length:
      return "maxLength";
    case ErrorCode::string_pattern:
      return "pattern";
    case ErrorCode::string_format:
      return "format";
    case ErrorCode::array_min_items:
      return "minItems";
    case ErrorCode::array_max_items:
      return "maxItems";
    case ErrorCode::array_unique_items:
      return "uniqueItems";
    case ErrorCode::array_contains:
      return "contains";
    case ErrorCode::object_min_properties:
      return "minProperties";
    case ErrorCode::object_max_properties:
      return "maxProperties";
    case ErrorCode::object_required:
      return "required";
    case ErrorCode::object_dependent_required:
      return "dependentRequired";
    case ErrorCode::object_read_only_property:
      return "readOnly";
    case ErrorCode::object_write_only_property:
      return "writeOnly";
    case ErrorCode::composition_any_of:
      return "anyOf";
    case ErrorCode::composition_one_of:
      return "oneOf";
    case ErrorCode::composition_not:
      return "not";
    default:
      return {};
  }
}

}  // namespace

[[nodiscard]] SchemaId ValidationRun::find_property(const SchemaRun& run, std::string_view key) const {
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

bool ValidationRun::check_member(SchemaId id, ValueView value, std::string_view name, ErrorPath* path) {
  if (path != nullptr) {
    path->push_key(name);
  }
  const bool track = collect_annotations();
  if (track) {
    LocationToken token;
    token.key = name;
    instance_tokens_.push_back(token);
  }
  const std::size_t member_checkpoint = annotations_.size();
  bool ok = check(id, value, path);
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
      add(path, request ? ErrorCode::object_read_only_property : ErrorCode::object_write_only_property,
          request ? "read-only property is not allowed in a request"
                  : "write-only property is not allowed in a response");
      ok = false;
      break;
    }
  }
  if (track) {
    instance_tokens_.pop_back();
  }
  if (path != nullptr) {
    path->pop_back();
  }
  return ok;
}

bool ValidationRun::check_element(SchemaId id, ValueView value, std::size_t index, ErrorPath* path) {
  if (path != nullptr) {
    path->push_index(index);
  }
  const bool track = collect_annotations();
  if (track) {
    LocationToken token;
    token.index = index;
    token.is_index = true;
    instance_tokens_.push_back(token);
  }
  const bool ok = check(id, value, path);
  if (track) {
    instance_tokens_.pop_back();
  }
  if (path != nullptr) {
    path->pop_back();
  }
  return ok;
}

[[nodiscard]] ValueView ValidationRun::make_string_view(std::string_view text) {
  std::unique_ptr<ParsedDocument> document(new ParsedDocument());
  DocumentBuilder builder;
  static_cast<void>(builder.make_string(text));
  *document = builder.finish();
  scratch_.push_back(std::move(document));
  return scratch_.back()->root();
}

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
  const double quotient = numeric_value / numeric_divisor;
  if (!std::isfinite(quotient)) {
    // The quotient overflowed, but the value can still be an exact multiple
    // (1e308 is a multiple of 0.5). fmod stays finite, so test the remainder
    // directly instead of reporting a false failure.
    return std::fmod(numeric_value, numeric_divisor) == 0.0;
  }
  const double nearest = std::round(quotient);
  const double tolerance = 4.0 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(quotient));
  return std::fabs(quotient - nearest) <= tolerance;
}

void ValidationRun::add(ErrorPath* path, ErrorCode code, const char* message) {
  if (path == nullptr) {
    return;
  }
  result_.mark_invalid();
  if (result_.error_count() >= options_.max_errors) {
    return;
  }
  ValidationError error;
  error.code = code;
  error.message = message;
  error.instance_path = *path;
  if (!schema_stack_.empty()) {
    const SchemaNode& current_node = schema_.node(schema_stack_.back());
    error.schema_path = make_schema_path(schema_.schema_path(current_node));
    const std::string_view keyword = keyword_for_error(code);
    if (!keyword.empty()) {
      error.schema_path.push_key(keyword);
    }
  }
  result_.add_error(std::move(error));
}

}  // namespace detail
}  // namespace oascpp::schema
