/**
 * @file error.hpp
 * @brief JSON Schema compilation and validation error codes (std::error_category).
 */

#pragma once

#include <cstdint>
#include <oascpp/error.hpp>
#include <string_view>
#include <system_error>

namespace oascpp::schema {

/** @brief Error codes owned by the JSON Schema compiler and validator. */
enum class SchemaError : std::uint16_t {
  none = 0,

  // Schema compilation / graph errors.
  schema_invalid,
  unsupported_dialect,
  unresolved_reference,

  // Schema keyword assertion failures.
  type_mismatch,
  enum_mismatch,
  const_mismatch,
  numeric_minimum,
  numeric_maximum,
  numeric_exclusive_minimum,
  numeric_exclusive_maximum,
  numeric_multiple_of,
  string_min_length,
  string_max_length,
  string_pattern,
  string_format,
  array_min_items,
  array_max_items,
  array_unique_items,
  array_contains,
  array_unevaluated_item,
  object_min_properties,
  object_max_properties,
  object_required,
  object_additional_property,
  object_property_names,
  object_dependent_required,
  object_unevaluated_property,
  object_read_only_property,
  object_write_only_property,
  composition_all_of,
  composition_any_of,
  composition_one_of,
  composition_not,
  composition_if_then_else,
};

[[nodiscard]] constexpr std::string_view to_string(SchemaError code) noexcept {
  switch (code) {
    case SchemaError::none:
      return "none";
    case SchemaError::schema_invalid:
      return "schema_invalid";
    case SchemaError::unsupported_dialect:
      return "unsupported_dialect";
    case SchemaError::unresolved_reference:
      return "unresolved_reference";
    case SchemaError::type_mismatch:
      return "type_mismatch";
    case SchemaError::enum_mismatch:
      return "enum_mismatch";
    case SchemaError::const_mismatch:
      return "const_mismatch";
    case SchemaError::numeric_minimum:
      return "numeric_minimum";
    case SchemaError::numeric_maximum:
      return "numeric_maximum";
    case SchemaError::numeric_exclusive_minimum:
      return "numeric_exclusive_minimum";
    case SchemaError::numeric_exclusive_maximum:
      return "numeric_exclusive_maximum";
    case SchemaError::numeric_multiple_of:
      return "numeric_multiple_of";
    case SchemaError::string_min_length:
      return "string_min_length";
    case SchemaError::string_max_length:
      return "string_max_length";
    case SchemaError::string_pattern:
      return "string_pattern";
    case SchemaError::string_format:
      return "string_format";
    case SchemaError::array_min_items:
      return "array_min_items";
    case SchemaError::array_max_items:
      return "array_max_items";
    case SchemaError::array_unique_items:
      return "array_unique_items";
    case SchemaError::array_contains:
      return "array_contains";
    case SchemaError::array_unevaluated_item:
      return "array_unevaluated_item";
    case SchemaError::object_min_properties:
      return "object_min_properties";
    case SchemaError::object_max_properties:
      return "object_max_properties";
    case SchemaError::object_required:
      return "object_required";
    case SchemaError::object_additional_property:
      return "object_additional_property";
    case SchemaError::object_property_names:
      return "object_property_names";
    case SchemaError::object_dependent_required:
      return "object_dependent_required";
    case SchemaError::object_unevaluated_property:
      return "object_unevaluated_property";
    case SchemaError::object_read_only_property:
      return "object_read_only_property";
    case SchemaError::object_write_only_property:
      return "object_write_only_property";
    case SchemaError::composition_all_of:
      return "composition_all_of";
    case SchemaError::composition_any_of:
      return "composition_any_of";
    case SchemaError::composition_one_of:
      return "composition_one_of";
    case SchemaError::composition_not:
      return "composition_not";
    case SchemaError::composition_if_then_else:
      return "composition_if_then_else";
  }
  return "unknown";
}

/** @brief std::error_category singleton for oascpp::schema::SchemaError. */
[[nodiscard]] const std::error_category& schema_error_category() noexcept;

/** @brief ADL hook enabling implicit conversion from SchemaError to std::error_code. */
[[nodiscard]] std::error_code make_error_code(SchemaError code) noexcept;

}  // namespace oascpp::schema

namespace std {

template <>
struct is_error_code_enum<oascpp::schema::SchemaError> : true_type {};

}  // namespace std
