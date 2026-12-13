/**
 * @file error.cpp
 * @brief std::error_category implementation for oascpp::openapi::OpenApiError.
 */

#include <oascpp/openapi/error.hpp>

namespace oascpp::openapi {
namespace {

class OpenApiErrorCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "oascpp.openapi"; }

  std::string message(int ev) const override { return std::string(to_string(static_cast<OpenApiError>(ev))); }

  std::error_condition default_error_condition(int ev) const noexcept override {
    switch (static_cast<OpenApiError>(ev)) {
      case OpenApiError::none:
        return make_error_condition(ErrorCondition::none);
      case OpenApiError::route_not_found:
      case OpenApiError::parameter_missing:
      case OpenApiError::parameter_invalid:
      case OpenApiError::request_body_missing:
      case OpenApiError::media_type_unsupported:
      case OpenApiError::response_status_unmatched:
        return make_error_condition(ErrorCondition::openapi_error);
    }
    return std::error_condition(ev, *this);
  }
};

}  // namespace

const std::error_category& openapi_error_category() noexcept {
  static const OpenApiErrorCategory instance;
  return instance;
}

std::error_code make_error_code(OpenApiError code) noexcept {
  return std::error_code(static_cast<int>(code), openapi_error_category());
}

}  // namespace oascpp::openapi
