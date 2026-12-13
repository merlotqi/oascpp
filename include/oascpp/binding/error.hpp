/**
 * @file error.hpp
 * @brief C++ binding registration and decode error codes (std::error_category).
 *
 * Design notes
 * ------------
 * `BindingError` owns only the errors that belong to the binding layer itself:
 * currently, a requested C++ type has no registered decoder. Type mismatches,
 * missing fields, and enum failures are not owned here; they are reported with
 * `CoreError` or `schema::SchemaError` because those failures describe the
 * input value or schema semantics, not the binding registry.
 *
 * The enum participates in the standard `std::error_code` system. `make_error_code()`
 * is the ADL hook that turns a `BindingError` into an error code with the
 * `"oascpp.binding"` category, and `default_error_condition()` maps it to the
 * coarse `ErrorCondition::binding_error` category. This lets callers write
 * either precise checks (`ec == BindingError::not_registered`) or coarse checks
 * (`ec == ErrorCondition::binding_error`).
 *
 * The category object is a function-local static singleton. It has no dynamic
 * initialization order dependency and performs no per-error allocation. Only
 * the human-readable `message()` string may allocate, which is acceptable for
 * cold diagnostic paths.
 */

#pragma once

#include <cstdint>
#include <oascpp/error.hpp>
#include <string_view>
#include <system_error>

namespace oascpp {

/**
 * @brief Error codes owned by the runtime and static C++ binding layer.
 *
 * The enum is intentionally small. Input-shape failures belong to CoreError or
 * SchemaError; BindingError is only for failures caused by the binding setup
 * itself. Keeping domains separate prevents a future HTTP/runtime concept from
 * forcing unrelated codes into this enum.
 */
enum class BindingError : std::uint16_t {
  none = 0,        // No error; an empty std::error_code is produced for this value.
  not_registered,  // A requested C++ type has no decoder in the registry.
};

// Stable machine-facing names. The `not_registered` name intentionally differs
// from the enumerator spelling because the string is part of the public
// diagnostic vocabulary and matches the historical error text.
[[nodiscard]] constexpr std::string_view to_string(BindingError code) noexcept {
  switch (code) {
    case BindingError::none:
      return "none";
    case BindingError::not_registered:
      return "binding_not_registered";
  }
  return "unknown";
}

/** @brief std::error_category singleton for oascpp::BindingError. */
[[nodiscard]] const std::error_category& binding_error_category() noexcept;

/** @brief ADL hook enabling implicit conversion from BindingError to std::error_code. */
[[nodiscard]] std::error_code make_error_code(BindingError code) noexcept;

}  // namespace oascpp

namespace std {

template <>
struct is_error_code_enum<oascpp::BindingError> : true_type {};

}  // namespace std
