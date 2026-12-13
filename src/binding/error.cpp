/**
 * @file error.cpp
 * @brief std::error_category implementation for oascpp::BindingError.
 */

#include <oascpp/binding/error.hpp>

namespace oascpp {
namespace {

class BindingErrorCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "oascpp.binding"; }

  std::string message(int ev) const override { return std::string(to_string(static_cast<BindingError>(ev))); }

  std::error_condition default_error_condition(int ev) const noexcept override {
    switch (static_cast<BindingError>(ev)) {
      case BindingError::none:
        return make_error_condition(ErrorCondition::none);
      case BindingError::not_registered:
        return make_error_condition(ErrorCondition::binding_error);
    }
    return std::error_condition(ev, *this);
  }
};

}  // namespace

const std::error_category& binding_error_category() noexcept {
  static const BindingErrorCategory instance;
  return instance;
}

std::error_code make_error_code(BindingError code) noexcept {
  return std::error_code(static_cast<int>(code), binding_error_category());
}

}  // namespace oascpp
