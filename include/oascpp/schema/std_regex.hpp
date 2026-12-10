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
namespace std_regex_detail {

// std::regex has no Unicode property support, and a byte-oriented engine cannot
// provide one without a Unicode database. The common property escapes are
// therefore rewritten into byte-oriented character classes: every non-ASCII byte
// counts as a letter, which is right for the shapes `\p{L}+` is normally used
// for and deliberately approximate elsewhere. Unknown properties are left alone
// so they fail to compile instead of silently matching everything.
[[nodiscard]] inline std::string translate_unicode_classes(std::string_view pattern) {
  std::string out;
  out.reserve(pattern.size());
  for (std::size_t index = 0; index < pattern.size(); ++index) {
    if (pattern[index] != '\\' || index + 2 >= pattern.size() || pattern[index + 1] != 'p' ||
        pattern[index + 2] != '{') {
      out.push_back(pattern[index]);
      continue;
    }
    const std::size_t close = pattern.find('}', index + 3);
    if (close == std::string_view::npos) {
      out.push_back(pattern[index]);
      continue;
    }
    const std::string_view name = pattern.substr(index + 3, close - index - 3);
    if (name == "L" || name == "Letter" || name == "Alphabetic" || name == "Lu" || name == "Ll" || name == "Lt" ||
        name == "Lm" || name == "Lo") {
      out += "[A-Za-z\\x80-\\xFF]";
    } else if (name == "N" || name == "Nd" || name == "Number" || name == "Digit") {
      out += "[0-9]";
    } else if (name == "Z" || name == "Zs" || name == "Separator" || name == "White_Space") {
      out += "[ \\t\\n\\r\\f\\v]";
    } else if (name == "P" || name == "Punctuation") {
      out += "[[:punct:]]";
    } else {
      out.append(pattern.substr(index, close - index + 1));
    }
    index = close;
  }
  return out;
}

}  // namespace std_regex_detail

// True when `pattern` compiles as an ECMAScript regular expression.
[[nodiscard]] inline bool is_valid_std_regex(std::string_view pattern) {
  try {
    const std::regex expression(std_regex_detail::translate_unicode_classes(pattern), std::regex_constants::ECMAScript);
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
      const std::regex expression(std_regex_detail::translate_unicode_classes(pattern),
                                  std::regex_constants::ECMAScript);
      return std::regex_search(candidate.begin(), candidate.end(), expression);
    } catch (const std::regex_error&) {
      return false;
    }
  };
}

}  // namespace oascpp::schema
