/**
 * @file error.cpp
 * @brief CoreError & ErrorCondition categories, ErrorPath rendering, and ValidationResult.
 */

#include <oascpp/error.hpp>
#include <oascpp/json_pointer.hpp>

namespace oascpp {
namespace {

constexpr ErrorCondition classify_core_error(CoreError code) noexcept {
  switch (code) {
    case CoreError::none:
      return ErrorCondition::none;
    case CoreError::parse_error:
      return ErrorCondition::parse_error;
    case CoreError::circular_reference:
    case CoreError::max_depth_exceeded:
      return ErrorCondition::schema_error;
    case CoreError::missing_field:
    case CoreError::unexpected_field:
    case CoreError::invalid_type:
    case CoreError::invalid_value:
      return ErrorCondition::validation_error;
  }
  return ErrorCondition::none;
}

class CoreErrorCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "oascpp.core"; }

  std::string message(int ev) const override { return std::string(oascpp::to_string(static_cast<CoreError>(ev))); }

  std::error_condition default_error_condition(int ev) const noexcept override {
    const ErrorCondition cond = classify_core_error(static_cast<CoreError>(ev));
    if (cond == ErrorCondition::none && ev != 0) {
      return std::error_condition(ev, *this);
    }
    return make_error_condition(cond);
  }
};

class ErrorConditionCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "oascpp.condition"; }

  std::string message(int ev) const override { return std::string(oascpp::to_string(static_cast<ErrorCondition>(ev))); }
};

}  // namespace

const std::error_category& core_error_category() noexcept {
  static const CoreErrorCategory instance;
  return instance;
}

const std::error_category& error_condition_category() noexcept {
  static const ErrorConditionCategory instance;
  return instance;
}

std::error_code make_error_code(CoreError code) noexcept {
  return std::error_code(static_cast<int>(code), core_error_category());
}

std::error_condition make_error_condition(ErrorCondition condition) noexcept {
  return std::error_condition(static_cast<int>(condition), error_condition_category());
}

ErrorPath& ErrorPath::push_key(std::string_view key) {
  Token token;
  if (!key.empty()) {
    token.key.assign(key.data(), key.size());
  }
  tokens_.push_back(std::move(token));
  return *this;
}

ErrorPath& ErrorPath::push_index(std::size_t index) {
  Token token;
  token.index = index;
  token.is_index = true;
  tokens_.push_back(std::move(token));
  return *this;
}

void ErrorPath::pop_back() noexcept {
  if (!tokens_.empty()) {
    tokens_.pop_back();
  }
}

bool ErrorPath::empty() const noexcept { return tokens_.empty(); }

std::size_t ErrorPath::depth() const noexcept { return tokens_.size(); }

const std::vector<ErrorPath::Token>& ErrorPath::tokens() const noexcept { return tokens_; }

std::string ErrorPath::to_string() const {
  std::string out;
  for (const Token& token : tokens_) {
    out.push_back('/');
    if (token.is_index) {
      out.append(std::to_string(token.index));
    } else {
      append_escaped_pointer_token(out, token.key);
    }
  }
  return out;
}

std::string ValidationError::to_string() const {
  std::string out = instance_path.empty() ? std::string("/") : instance_path.to_string();
  out.append(": ");
  if (!keyword.empty()) {
    out.push_back('[');
    out.append(keyword);
    out.append("] ");
  }
  if (!message.empty()) {
    out.append(message);
  } else {
    out.append(code.message());
  }
  if (!expected.empty() && !actual.empty()) {
    out.append(" (expected ");
    out.append(expected);
    out.append(", got ");
    out.append(actual);
    out.push_back(')');
  } else if (!expected.empty()) {
    out.append(" (expected ");
    out.append(expected);
    out.push_back(')');
  } else if (!actual.empty()) {
    out.append(" (got ");
    out.append(actual);
    out.push_back(')');
  }
  return out;
}

bool ValidationResult::ok() const noexcept { return valid_ && complete_; }

ValidationResult::operator bool() const noexcept { return ok(); }

ValidationStatus ValidationResult::status() const noexcept {
  if (!valid_) {
    return ValidationStatus::invalid;
  }
  if (!complete_) {
    return ValidationStatus::incomplete;
  }
  return ValidationStatus::valid;
}

bool ValidationResult::complete() const noexcept { return complete_; }

std::string ValidationResult::summary(std::size_t max_errors) const {
  switch (status()) {
    case ValidationStatus::valid:
      return "valid";
    case ValidationStatus::incomplete:
      return "incomplete (missing pattern_matcher or format_checker)";
    case ValidationStatus::invalid:
      break;
  }
  if (errors_.empty() || max_errors == 0) {
    return "invalid";
  }
  const std::size_t limit = errors_.size() < max_errors ? errors_.size() : max_errors;
  std::string out;
  for (std::size_t i = 0; i < limit; ++i) {
    if (i > 0) {
      out.push_back('\n');
    }
    out.append(errors_[i].to_string());
  }
  if (errors_.size() > limit) {
    out.append("\n... and ");
    out.append(std::to_string(errors_.size() - limit));
    out.append(" more error(s)");
  }
  return out;
}

std::size_t ValidationResult::error_count() const noexcept { return errors_.size(); }

bool ValidationResult::empty() const noexcept { return errors_.empty(); }

const std::vector<ValidationError>& ValidationResult::errors() const noexcept { return errors_; }

const ValidationError* ValidationResult::first_error() const noexcept {
  return errors_.empty() ? nullptr : &errors_.front();
}

std::error_code ValidationResult::first_error_code() const noexcept {
  return errors_.empty() ? std::error_code{} : errors_.front().code;
}

void ValidationResult::add_error(ValidationError error) {
  valid_ = false;
  errors_.push_back(std::move(error));
}

void ValidationResult::mark_invalid() noexcept { valid_ = false; }

void ValidationResult::mark_incomplete() noexcept { complete_ = false; }

void ValidationResult::reserve(std::size_t count) { errors_.reserve(count); }

void ValidationResult::add(std::error_code code) {
  ValidationError error;
  error.code = code;
  errors_.push_back(std::move(error));
  valid_ = false;
}

void ValidationResult::clear() noexcept {
  errors_.clear();
  valid_ = true;
  complete_ = true;
}

}  // namespace oascpp
