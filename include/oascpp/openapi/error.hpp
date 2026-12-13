/**
 * @file error.hpp
 * @brief OpenAPI target resolution and parameter error codes (std::error_category).
 */

#pragma once

#include <cstdint>
#include <oascpp/error.hpp>
#include <string_view>
#include <system_error>

namespace oascpp::openapi {

/** @brief Error codes owned by the OpenAPI document and target resolution layer. */
enum class OpenApiError : std::uint16_t {
  none = 0,
  route_not_found,
  parameter_missing,
  parameter_invalid,
  request_body_missing,
  media_type_unsupported,
  response_status_unmatched,
};

[[nodiscard]] constexpr std::string_view to_string(OpenApiError code) noexcept {
  switch (code) {
    case OpenApiError::none:
      return "none";
    case OpenApiError::route_not_found:
      return "route_not_found";
    case OpenApiError::parameter_missing:
      return "parameter_missing";
    case OpenApiError::parameter_invalid:
      return "parameter_invalid";
    case OpenApiError::request_body_missing:
      return "request_body_missing";
    case OpenApiError::media_type_unsupported:
      return "media_type_unsupported";
    case OpenApiError::response_status_unmatched:
      return "response_status_unmatched";
  }
  return "unknown";
}

/** @brief std::error_category singleton for oascpp::openapi::OpenApiError. */
[[nodiscard]] const std::error_category& openapi_error_category() noexcept;

/** @brief ADL hook enabling implicit conversion from OpenApiError to std::error_code. */
[[nodiscard]] std::error_code make_error_code(OpenApiError code) noexcept;

}  // namespace oascpp::openapi

namespace std {

template <>
struct is_error_code_enum<oascpp::openapi::OpenApiError> : true_type {};

}  // namespace std
