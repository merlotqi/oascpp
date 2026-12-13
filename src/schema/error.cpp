/**
 * @file error.cpp
 * @brief std::error_category implementation for oascpp::schema::SchemaError.
 */

#include <oascpp/schema/error.hpp>

namespace oascpp::schema {
namespace {

constexpr ErrorCondition classify_schema_error(SchemaError code) noexcept {
  switch (code) {
    case SchemaError::none:
      return ErrorCondition::none;
    case SchemaError::schema_invalid:
    case SchemaError::unsupported_dialect:
    case SchemaError::unresolved_reference:
      return ErrorCondition::schema_error;
    case SchemaError::type_mismatch:
    case SchemaError::enum_mismatch:
    case SchemaError::const_mismatch:
    case SchemaError::numeric_minimum:
    case SchemaError::numeric_maximum:
    case SchemaError::numeric_exclusive_minimum:
    case SchemaError::numeric_exclusive_maximum:
    case SchemaError::numeric_multiple_of:
    case SchemaError::string_min_length:
    case SchemaError::string_max_length:
    case SchemaError::string_pattern:
    case SchemaError::string_format:
    case SchemaError::array_min_items:
    case SchemaError::array_max_items:
    case SchemaError::array_unique_items:
    case SchemaError::array_contains:
    case SchemaError::array_unevaluated_item:
    case SchemaError::object_min_properties:
    case SchemaError::object_max_properties:
    case SchemaError::object_required:
    case SchemaError::object_additional_property:
    case SchemaError::object_property_names:
    case SchemaError::object_dependent_required:
    case SchemaError::object_unevaluated_property:
    case SchemaError::object_read_only_property:
    case SchemaError::object_write_only_property:
    case SchemaError::composition_all_of:
    case SchemaError::composition_any_of:
    case SchemaError::composition_one_of:
    case SchemaError::composition_not:
    case SchemaError::composition_if_then_else:
      return ErrorCondition::validation_error;
  }
  return ErrorCondition::none;
}

class SchemaErrorCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "oascpp.schema"; }

  std::string message(int ev) const override { return std::string(to_string(static_cast<SchemaError>(ev))); }

  std::error_condition default_error_condition(int ev) const noexcept override {
    const ErrorCondition cond = classify_schema_error(static_cast<SchemaError>(ev));
    if (cond == ErrorCondition::none && ev != 0) {
      return std::error_condition(ev, *this);
    }
    return make_error_condition(cond);
  }
};

}  // namespace

const std::error_category& schema_error_category() noexcept {
  static const SchemaErrorCategory instance;
  return instance;
}

std::error_code make_error_code(SchemaError code) noexcept {
  return std::error_code(static_cast<int>(code), schema_error_category());
}

}  // namespace oascpp::schema
