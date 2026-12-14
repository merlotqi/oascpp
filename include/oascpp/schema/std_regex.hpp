/**
 * @file std_regex.hpp
 * @brief Opt-in std::regex based PatternMatcher.
 *
 * @deprecated Include <oascpp/schema/ecma_262_regex.hpp> instead. The built-in
 * engine is linear-time, code-point correct, and used by default without pulling
 * <regex> into the build. This header remains only as a fallback for constructs
 * the built-in engine does not implement (lookaround, backreferences, ...) and
 * for differential testing against std::regex.
 *
 * This header is deliberately not compiled into the library: including it
 * pulls in <regex> and its code bloat, which the core avoids on purpose.
 */

#pragma once

#pragma message("oascpp/schema/std_regex.hpp is deprecated; include oascpp/schema/ecma_262_regex.hpp instead")

#include <algorithm>
#include <cstddef>
#include <memory>
#include <oascpp/schema/validator.hpp>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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
// NOTE: This overload compiles the pattern on every call.
[[nodiscard]] [[deprecated(
    "Use make_ecma_262_regex_matcher() from ecma_262_regex.hpp, or "
    "make_ecma_262_validation_options(); std::regex is byte-oriented, "
    "backtracks, and lacks Unicode property support.")]]
inline PatternMatcher make_std_regex_matcher() {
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
 * @brief Immutable table of pre-compiled ECMAScript std::regex patterns.
 *
 * Constructed once at startup from a CompiledSchema (or explicit pattern list)
 * and safe to share concurrently across threads and coroutines without locks.
 * Hot-path lookups perform a binary search over a contiguous sorted array with
 * zero mutexes and zero regex recompilation.
 */
class CompiledStdRegexTable {
 public:
  CompiledStdRegexTable() = default;

  explicit CompiledStdRegexTable(const CompiledSchema& schema) : CompiledStdRegexTable(schema.patterns()) {}

  explicit CompiledStdRegexTable(const std::vector<std::string_view>& patterns) {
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
        // `nosubs` avoids submatch capture bookkeeping when no backreference is present.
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

  /**
   * @brief Matches @p candidate against @p pattern using the pre-compiled table.
   *
   * Patterns present in the table are matched directly against their pre-compiled
   * std::regex (invalid patterns return false without throwing). Patterns absent
   * from the table fall back to on-demand compilation so reusing one matcher
   * across schemas remains correct.
   */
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

  /** @brief Wraps a shared immutable copy of this table in a PatternMatcher. */
  [[nodiscard]] PatternMatcher into_matcher() && {
    auto shared = std::make_shared<const CompiledStdRegexTable>(std::move(*this));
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

/**
 * @brief Pre-compiles every `pattern` and `patternProperties` regex in @p schema
 *        into an immutable, lock-free PatternMatcher.
 */
[[nodiscard]] [[deprecated(
    "Use make_ecma_262_regex_matcher(schema) from ecma_262_regex.hpp, or "
    "make_ecma_262_validation_options(schema); std::regex is byte-oriented, "
    "backtracks, and lacks Unicode property support.")]]
inline PatternMatcher make_std_regex_matcher(const CompiledSchema& schema) {
  return CompiledStdRegexTable(schema).into_matcher();
}

/**
 * @brief Pre-compiles an explicit list of regex patterns into an immutable,
 *        lock-free PatternMatcher.
 */
[[nodiscard]] [[deprecated(
    "Use make_ecma_262_regex_matcher(patterns) from ecma_262_regex.hpp; "
    "std::regex is byte-oriented, backtracks, and lacks Unicode property support.")]]
inline PatternMatcher make_std_regex_matcher(const std::vector<std::string_view>& patterns) {
  return CompiledStdRegexTable(patterns).into_matcher();
}

}  // namespace oascpp::schema
