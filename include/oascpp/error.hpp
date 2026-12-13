/**
 * @file error.hpp
 * @brief Core error codes, std::error_category integration, and ValidationResult.
 *
 * Error identity across oascpp uses standard std::error_code so each layer
 * (core, schema, openapi, binding) and user callbacks (e.g. bind_custom) can
 * define independent std::error_category domains without coupling.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <oascpp/json_pointer.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace oascpp {

/**
 * @brief Coarse semantic error categories for std::error_condition matching.
 * @note Allows callers to branch on error domain (e.g. `ec == ErrorCondition::validation_error`)
 *       without enumerating every fine-grained domain error code.
 */
enum class ErrorCondition : std::uint8_t {
  none = 0,
  parse_error = 1,
  schema_error = 2,
  validation_error = 3,
  openapi_error = 4,
  binding_error = 5,
};

[[nodiscard]] constexpr std::string_view to_string(ErrorCondition condition) noexcept {
  switch (condition) {
    case ErrorCondition::none:
      return "none";
    case ErrorCondition::parse_error:
      return "parse_error";
    case ErrorCondition::schema_error:
      return "schema_error";
    case ErrorCondition::validation_error:
      return "validation_error";
    case ErrorCondition::openapi_error:
      return "openapi_error";
    case ErrorCondition::binding_error:
      return "binding_error";
  }
  return "unknown";
}

/**
 * @brief Structural and value-layer error codes owned by the core library.
 * @note Domain-specific errors live in <oascpp/schema/error.hpp>,
 *       <oascpp/openapi/error.hpp>, and <oascpp/binding/error.hpp>.
 */
enum class CoreError : std::uint16_t {
  none = 0,
  parse_error,
  missing_field,
  unexpected_field,
  invalid_type,
  invalid_value,
  circular_reference,
  max_depth_exceeded,
};

[[nodiscard]] constexpr std::string_view to_string(CoreError code) noexcept {
  switch (code) {
    case CoreError::none:
      return "none";
    case CoreError::parse_error:
      return "parse_error";
    case CoreError::missing_field:
      return "missing_field";
    case CoreError::unexpected_field:
      return "unexpected_field";
    case CoreError::invalid_type:
      return "invalid_type";
    case CoreError::invalid_value:
      return "invalid_value";
    case CoreError::circular_reference:
      return "circular_reference";
    case CoreError::max_depth_exceeded:
      return "max_depth_exceeded";
  }
  return "unknown";
}

/** @brief std::error_category singleton for oascpp::CoreError. */
[[nodiscard]] const std::error_category& core_error_category() noexcept;

/** @brief std::error_category singleton for oascpp::ErrorCondition. */
[[nodiscard]] const std::error_category& error_condition_category() noexcept;

/** @brief ADL hook enabling implicit conversion from CoreError to std::error_code. */
[[nodiscard]] std::error_code make_error_code(CoreError code) noexcept;

/** @brief ADL hook enabling implicit conversion from ErrorCondition to std::error_condition. */
[[nodiscard]] std::error_condition make_error_condition(ErrorCondition condition) noexcept;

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

/** @brief Three-state validation verdict distinguishing invalid from incomplete. */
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

/** @brief One diagnostic: std::error_code, instance/schema pointers and informational text. */
struct ValidationError {
  std::error_code code;
  ErrorPath instance_path;
  ErrorPath schema_path;
  std::string keyword;
  std::string message;
  std::string expected;
  std::string actual;

  [[nodiscard]] std::string to_string() const;
};

namespace detail {
struct ValidationResultAccess;
}  // namespace detail

/**
 * @brief Accumulates diagnostics instead of aborting on the first failure.
 * @note A result is ok only when no failure was found and every applicable
 *       assertion was evaluated. Missing callbacks make it incomplete;
 *       max_errors may omit diagnostics without changing validation status.
 *       Read-only to public callers; internal validators populate it via
 *       detail::ValidationResultAccess.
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
  /** @brief First error's std::error_code, or empty std::error_code{} when none. */
  [[nodiscard]] std::error_code first_error_code() const noexcept;

 private:
  friend struct detail::ValidationResultAccess;

  void add_error(ValidationError error);
  void mark_invalid() noexcept;
  void mark_incomplete() noexcept;
  void reserve(std::size_t count);
  void add(std::error_code code);
  void clear() noexcept;

  bool valid_ = true;
  bool complete_ = true;
  std::vector<ValidationError> errors_;
};

namespace detail {

/** @brief Internal mutation seam for validator, binding, and OpenAPI layers. */
struct ValidationResultAccess {
  static void add_error(ValidationResult& result, ValidationError error) { result.add_error(std::move(error)); }
  static void mark_invalid(ValidationResult& result) noexcept { result.mark_invalid(); }
  static void mark_incomplete(ValidationResult& result) noexcept { result.mark_incomplete(); }
  static void reserve(ValidationResult& result, std::size_t count) { result.reserve(count); }
  static void add(ValidationResult& result, std::error_code code) { result.add(code); }
  static void clear(ValidationResult& result) noexcept { result.clear(); }
};

}  // namespace detail

}  // namespace oascpp

namespace std {

template <>
struct is_error_code_enum<oascpp::CoreError> : true_type {};

template <>
struct is_error_condition_enum<oascpp::ErrorCondition> : true_type {};

}  // namespace std
