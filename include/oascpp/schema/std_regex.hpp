#pragma once

// Opt-in std::regex based PatternMatcher.
//
// This header is deliberately NOT part of liboascpp: including it pulls in
// <regex> and its code bloat, which the core library avoids on purpose. Users
// who want ECMAScript patterns in production trade that cost knowingly.

#include <oascpp/schema/validator.hpp>
#include <regex>
#include <string>
#include <string_view>

namespace oascpp::schema {

// True when `pattern` compiles as an ECMAScript regular expression.
[[nodiscard]] inline bool is_valid_std_regex(std::string_view pattern) {
  try {
    const std::regex expression(std::string(pattern), std::regex_constants::ECMAScript);
    static_cast<void>(expression);
    return true;
  } catch (const std::regex_error&) {
    return false;
  }
}

// JSON Schema `pattern` is unanchored, so this uses regex_search rather than
// regex_match. An uncompilable pattern matches nothing instead of throwing.
[[nodiscard]] inline PatternMatcher make_std_regex_matcher() {
  return [](std::string_view pattern, std::string_view candidate) {
    try {
      const std::regex expression(std::string(pattern), std::regex_constants::ECMAScript);
      return std::regex_search(candidate.begin(), candidate.end(), expression);
    } catch (const std::regex_error&) {
      return false;
    }
  };
}

}  // namespace oascpp::schema
