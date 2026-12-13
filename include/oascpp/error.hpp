/**
 * @file error.hpp
 * @brief Stable error codes and accumulating validation diagnostics.
 *
 * Code plus pointer paths are the stable machine surface; free-form messages
 * are informational and may change between releases.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <oascpp/json_pointer.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp {

/**
 * @brief Machine-readable failure categories shared by validation, binding and runtime layers.
 * @note Messages are informational; callers should branch on the code and instance/schema paths.
 */
enum class ErrorCode : std::uint16_t {
  none = 0,

  // Structural problems: the input is not a well-formed document of the
  // expected shape, before any schema is applied.
  parse_error,
  missing_field,
  unexpected_field,
  invalid_type,
  invalid_value,
  unresolved_reference,
  circular_reference,
  schema_invalid,
  unsupported_dialect,

  // Schema keyword failures.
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

  // Runtime problems: routing, parameters, bodies, responses, security.
  route_not_found,
  method_not_allowed,
  parameter_missing,
  parameter_invalid,
  request_body_missing,
  request_body_invalid,
  media_type_unsupported,
  response_status_unmatched,
  response_body_invalid,
  security_unsatisfied,

  binding_not_registered,
};

[[nodiscard]] constexpr std::string_view to_string(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::none:
      return "none";
    case ErrorCode::parse_error:
      return "parse_error";
    case ErrorCode::missing_field:
      return "missing_field";
    case ErrorCode::unexpected_field:
      return "unexpected_field";
    case ErrorCode::invalid_type:
      return "invalid_type";
    case ErrorCode::invalid_value:
      return "invalid_value";
    case ErrorCode::unresolved_reference:
      return "unresolved_reference";
    case ErrorCode::circular_reference:
      return "circular_reference";
    case ErrorCode::schema_invalid:
      return "schema_invalid";
    case ErrorCode::unsupported_dialect:
      return "unsupported_dialect";
    case ErrorCode::type_mismatch:
      return "type_mismatch";
    case ErrorCode::enum_mismatch:
      return "enum_mismatch";
    case ErrorCode::const_mismatch:
      return "const_mismatch";
    case ErrorCode::numeric_minimum:
      return "numeric_minimum";
    case ErrorCode::numeric_maximum:
      return "numeric_maximum";
    case ErrorCode::numeric_exclusive_minimum:
      return "numeric_exclusive_minimum";
    case ErrorCode::numeric_exclusive_maximum:
      return "numeric_exclusive_maximum";
    case ErrorCode::numeric_multiple_of:
      return "numeric_multiple_of";
    case ErrorCode::string_min_length:
      return "string_min_length";
    case ErrorCode::string_max_length:
      return "string_max_length";
    case ErrorCode::string_pattern:
      return "string_pattern";
    case ErrorCode::string_format:
      return "string_format";
    case ErrorCode::array_min_items:
      return "array_min_items";
    case ErrorCode::array_max_items:
      return "array_max_items";
    case ErrorCode::array_unique_items:
      return "array_unique_items";
    case ErrorCode::array_contains:
      return "array_contains";
    case ErrorCode::array_unevaluated_item:
      return "array_unevaluated_item";
    case ErrorCode::object_min_properties:
      return "object_min_properties";
    case ErrorCode::object_max_properties:
      return "object_max_properties";
    case ErrorCode::object_required:
      return "object_required";
    case ErrorCode::object_additional_property:
      return "object_additional_property";
    case ErrorCode::object_property_names:
      return "object_property_names";
    case ErrorCode::object_dependent_required:
      return "object_dependent_required";
    case ErrorCode::object_unevaluated_property:
      return "object_unevaluated_property";
    case ErrorCode::object_read_only_property:
      return "object_read_only_property";
    case ErrorCode::object_write_only_property:
      return "object_write_only_property";
    case ErrorCode::composition_all_of:
      return "composition_all_of";
    case ErrorCode::composition_any_of:
      return "composition_any_of";
    case ErrorCode::composition_one_of:
      return "composition_one_of";
    case ErrorCode::composition_not:
      return "composition_not";
    case ErrorCode::composition_if_then_else:
      return "composition_if_then_else";
    case ErrorCode::route_not_found:
      return "route_not_found";
    case ErrorCode::method_not_allowed:
      return "method_not_allowed";
    case ErrorCode::parameter_missing:
      return "parameter_missing";
    case ErrorCode::parameter_invalid:
      return "parameter_invalid";
    case ErrorCode::request_body_missing:
      return "request_body_missing";
    case ErrorCode::request_body_invalid:
      return "request_body_invalid";
    case ErrorCode::media_type_unsupported:
      return "media_type_unsupported";
    case ErrorCode::response_status_unmatched:
      return "response_status_unmatched";
    case ErrorCode::response_body_invalid:
      return "response_body_invalid";
    case ErrorCode::security_unsatisfied:
      return "security_unsatisfied";
    case ErrorCode::binding_not_registered:
      return "binding_not_registered";
  }
  return "unknown";
}

/**
 * @brief Owned JSON Pointer built incrementally while walking a document.
 * @note Tokens are copied, so a path outlives the document it describes. Error
 *       paths are cold; the allocation here is acceptable on failure paths.
 */
class ErrorPath {
 public:
  struct Token {
    std::string key;
    std::size_t index = 0;
    bool is_index = false;
  };

  ErrorPath() = default;

  ErrorPath& push_key(std::string_view key);
  ErrorPath& push_index(std::size_t index);

  // Walks that push a token before descending have to pop it again.
  void pop_back() noexcept;

  [[nodiscard]] bool empty() const noexcept;
  [[nodiscard]] std::size_t depth() const noexcept;
  [[nodiscard]] const std::vector<Token>& tokens() const noexcept;
  [[nodiscard]] std::string to_string() const;

 private:
  std::vector<Token> tokens_;
};

/** @brief Three-state verdict for a validation pass. */
enum class ValidationStatus : std::uint8_t {
  valid = 0,
  invalid = 1,
  incomplete = 2,
};

[[nodiscard]] constexpr std::string_view to_string(ValidationStatus status) noexcept {
  switch (status) {
    case ValidationStatus::valid:
      return "valid";
    case ValidationStatus::invalid:
      return "invalid";
    case ValidationStatus::incomplete:
      return "incomplete";
  }
  return "unknown";
}

/** @brief One diagnostic: stable code, instance/schema pointers and informational text. */
struct ValidationError {
  ErrorCode code = ErrorCode::none;
  ErrorPath instance_path;
  ErrorPath schema_path;
  std::string keyword;
  std::string message;
  std::string expected;
  std::string actual;

  [[nodiscard]] std::string to_string() const;
};

/**
 * @brief Accumulates diagnostics instead of aborting on the first failure.
 * @note A result is ok only when no failure was found and every applicable
 *       assertion was evaluated. Missing callbacks make it incomplete;
 *       max_errors may omit diagnostics without changing validation status.
 */
class ValidationResult {
 public:
  ValidationResult() = default;

  /** @brief True only when no failure was found and all applicable assertions ran. */
  [[nodiscard]] bool ok() const noexcept;
  explicit operator bool() const noexcept;
  /** @brief Three-state verdict: invalid overrides incomplete. */
  [[nodiscard]] ValidationStatus status() const noexcept;
  /** @brief False when an applicable assertion could not run, e.g. no pattern matcher. */
  [[nodiscard]] bool complete() const noexcept;
  /** @brief Human-readable summary of the validation verdict and up to @p max_errors diagnostics. */
  [[nodiscard]] std::string summary(std::size_t max_errors = 5) const;

  [[nodiscard]] std::size_t error_count() const noexcept;
  [[nodiscard]] bool empty() const noexcept;

  [[nodiscard]] const std::vector<ValidationError>& errors() const noexcept;
  [[nodiscard]] const ValidationError* first_error() const noexcept;
  [[nodiscard]] ErrorCode first_error_code() const noexcept;
  void add_error(ValidationError error);
  void mark_invalid() noexcept;
  void mark_incomplete() noexcept;

  /** @brief Pre-allocates space for diagnostics; keeps the valid case allocation free. */
  void reserve(std::size_t count);
  void add(ErrorCode code);
  void clear() noexcept;

 private:
  bool valid_ = true;
  bool complete_ = true;
  std::vector<ValidationError> errors_;
};

}  // namespace oascpp
