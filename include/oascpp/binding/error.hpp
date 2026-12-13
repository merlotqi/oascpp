/**
 * @file error.hpp
 * @brief C++ binding registration and decode error codes (std::error_category).
 */

#pragma once

#include <cstdint>
#include <oascpp/error.hpp>
#include <string_view>
#include <system_error>

namespace oascpp {

/** @brief Error codes owned by the runtime and static C++ binding layer. */
enum class BindingError : std::uint16_t {
  none = 0,
  not_registered,
};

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
