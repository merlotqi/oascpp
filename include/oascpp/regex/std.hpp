/**
 * @file std.hpp
 * @brief Opt-in standard-library regular expression engine.
 *
 * The ECMA-262 engine in ecma_262.hpp is the default for Schema validation.
 * This header remains available for differential testing and for explicitly
 * delegating constructs such as lookaround and backreferences.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <memory>
#include <oascpp/regex/match.hpp>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::regex {
namespace std_regex_detail {

// std::regex has no Unicode property support, and a byte-oriented engine cannot
// provide one without a Unicode database. Common property escapes are rewritten
// into byte-oriented classes, with every non-ASCII byte treated as a letter.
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
      out.append(pattern.substr(index));
      break;
    }
    const std::string_view name = pattern.substr(index + 3, close - index - 3);
    if (name == "L" || name == "Letter") {
      out += "[A-Za-z\\x80-\\xFF]";
    } else if (name == "Lu" || name == "Uppercase_Letter") {
      out += "[A-Z]";
    } else if (name == "Ll" || name == "Lowercase_Letter") {
      out += "[a-z]";
    } else if (name == "Nd" || name == "Decimal_Number" || name == "Digit" || name == "digit") {
      out += "[0-9]";
    } else if (name == "N" || name == "Number") {
      out += "[0-9]";
    } else if (name == "P" || name == "Punctuation" || name == "punct") {
      out += "[!-/:-@\\[-`{-~]";
    } else if (name == "Zs" || name == "Space_Separator" || name == "White_Space") {
      out += "[ \\t\\r\\n\\f\\v]";
    } else {
      out.append(pattern.substr(index, close - index + 1));
    }
    index = close;
  }
  return out;
}

}  // namespace std_regex_detail

/** @brief True when @p pattern compiles as a standard-library ECMAScript regex. */
[[nodiscard]] inline bool is_valid_std_regex(std::string_view pattern) {
  try {
    const std::regex expression(std_regex_detail::translate_unicode_classes(pattern), std::regex_constants::ECMAScript);
    static_cast<void>(expression);
    return true;
  } catch (const std::regex_error&) {
    return false;
  }
}

/**
 * @brief Returns a matcher that compiles the pattern on every call.
 */
[[nodiscard]] [[deprecated(
    "Use make_ecma_262_matcher() from oascpp/regex/ecma_262.hpp. "
    "std::regex is byte-oriented, backtracks, and lacks Unicode property support.")]]
inline Matcher make_std_matcher() {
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

/**
 * @brief Immutable table of precompiled ECMAScript std::regex patterns.
 *
 * Patterns absent from the table are compiled on demand. Invalid patterns
 * return false without throwing.
 */
class CompiledStdTable {
 public:
  CompiledStdTable() = default;

  explicit CompiledStdTable(const std::vector<std::string_view>& patterns) {
    std::vector<std::string_view> unique_patterns = patterns;
    std::sort(unique_patterns.begin(), unique_patterns.end());
    unique_patterns.erase(std::unique(unique_patterns.begin(), unique_patterns.end()), unique_patterns.end());

    entries_.reserve(unique_patterns.size());
    for (std::string_view raw : unique_patterns) {
      Entry entry;
      entry.pattern.assign(raw.data(), raw.size());
      try {
        std::regex_constants::syntax_option_type flags =
            std::regex_constants::ECMAScript | std::regex_constants::optimize;
        bool has_backref = false;
        for (std::size_t i = 0; i + 1 < raw.size(); ++i) {
          if (raw[i] == '\\') {
            if (raw[i + 1] >= '1' && raw[i + 1] <= '9') {
              has_backref = true;
              break;
            }
            ++i;
          }
        }
        if (!has_backref) {
          flags |= std::regex_constants::nosubs;
        }
        entry.expression = std::regex(std_regex_detail::translate_unicode_classes(raw), flags);
        entry.valid = true;
      } catch (const std::regex_error&) {
        entry.valid = false;
      }
      entries_.push_back(std::move(entry));
    }
  }

  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
  [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

  /** @brief Matches @p candidate against the named pattern. */
  [[nodiscard]] bool match(std::string_view pattern, std::string_view candidate) const {
    const auto it = std::lower_bound(
        entries_.begin(), entries_.end(), pattern,
        [](const Entry& entry, std::string_view needle) { return std::string_view(entry.pattern) < needle; });
    if (it != entries_.end() && std::string_view(it->pattern) == pattern) {
      if (!it->valid) {
        return false;
      }
      return std::regex_search(candidate.begin(), candidate.end(), it->expression);
    }
    try {
      const std::regex expression(std_regex_detail::translate_unicode_classes(pattern),
                                  std::regex_constants::ECMAScript);
      return std::regex_search(candidate.begin(), candidate.end(), expression);
    } catch (const std::regex_error&) {
      return false;
    }
  }

  /** @brief Wraps a shared immutable copy of this table in a Matcher. */
  [[nodiscard]] Matcher into_matcher() && {
    auto shared = std::make_shared<const CompiledStdTable>(std::move(*this));
    return [table = std::move(shared)](std::string_view pattern, std::string_view candidate) {
      return table->match(pattern, candidate);
    };
  }

 private:
  struct Entry {
    std::string pattern;
    std::regex expression;
    bool valid = false;
  };

  std::vector<Entry> entries_;
};

/** @brief Precompiles an explicit pattern list into a Matcher. */
[[nodiscard]] [[deprecated("Use the ECMA-262 engine. std::regex is byte-oriented and backtracks.")]]
inline Matcher make_std_matcher(const std::vector<std::string_view>& patterns) {
  return CompiledStdTable(patterns).into_matcher();
}

}  // namespace oascpp::regex
