/**
 * @file error.cpp
 * @brief std::error_category implementation for oascpp::BindingError.
 *
 * Design notes
 * ------------
 * This translation unit owns the single `BindingErrorCategory` instance and the
 * ADL conversion from `BindingError` to `std::error_code`. Keeping the category
 * implementation out of the public header prevents every binding consumer from
 * emitting its own copy of the virtual table and message logic.
 *
 * `default_error_condition()` is the bridge from the fine-grained domain code
 * to the coarse `ErrorCondition` vocabulary. `not_registered` means a binding
 * was not configured for the requested C++ type, so it maps to
 * `ErrorCondition::binding_error`. Unknown numeric values are preserved as a
 * category-local condition instead of being silently reclassified.
 */

#include <oascpp/binding/error.hpp>

namespace oascpp {
namespace {

class BindingErrorCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "oascpp.binding"; }

  std::string message(int ev) const override { return std::string(to_string(static_cast<BindingError>(ev))); }

  // This hook enables coarse comparisons such as:
  //   ec == ErrorCondition::binding_error
  // without knowing the exact BindingError enumerator. Unknown values keep
  // their own category so they are not misclassified as a known condition.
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
