/**
 * @file error.cpp
 * @brief ErrorPath rendering and ValidationResult bookkeeping.
 *
 * ValidationResult tracks three states that callers must not conflate: invalid
 * (an error was recorded, or mark_invalid() was called without recording one),
 * incomplete (an applicable assertion could not be evaluated at all), and
 * ok() == valid && complete. `incomplete` exists so that a missing pattern
 * matcher or format checker degrades to "unknown" instead of a silent pass.
 *
 * ErrorPath is materialised only on failure paths: building the token vector
 * allocates, and a successful validation must not pay for it.
 */

#include <oascpp/error.hpp>

namespace oascpp {

ErrorPath& ErrorPath::push_key(std::string_view key) {
  Token token;
  // An empty member name is still a token: to_string() must emit the '/'.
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
    const std::string_view fallback = oascpp::to_string(code);
    out.append(fallback.data(), fallback.size());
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

// A skipped assertion makes the result unusable as a pass, even when no error
// was recorded (e.g. an applicable pattern without a matcher).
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
  std::string out;
  const std::size_t count = errors_.size() < max_errors ? errors_.size() : max_errors;
  for (std::size_t i = 0; i < count; ++i) {
    if (i > 0) {
      out.push_back('\n');
    }
    out.append(errors_[i].to_string());
  }
  if (errors_.size() > max_errors) {
    out.append("\n... and ");
    out.append(std::to_string(errors_.size() - max_errors));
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

ErrorCode ValidationResult::first_error_code() const noexcept {
  return errors_.empty() ? ErrorCode::none : errors_.front().code;
}

void ValidationResult::add_error(ValidationError error) {
  valid_ = false;
  errors_.push_back(std::move(error));
}

void ValidationResult::mark_invalid() noexcept { valid_ = false; }

void ValidationResult::mark_incomplete() noexcept { complete_ = false; }

void ValidationResult::reserve(std::size_t count) { errors_.reserve(count); }

// Code-only variant used by callers that have no message to add; the resulting
// ValidationError has an empty message but still counts towards error_count().
void ValidationResult::add(ErrorCode code) {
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
