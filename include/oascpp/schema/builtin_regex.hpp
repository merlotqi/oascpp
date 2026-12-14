/**
 * @file builtin_regex.hpp
 * @brief Opt-in PatternMatcher backed by the built-in linear-time engine.
 *
 * presets.hpp is the std::regex preset and pulls in <regex> through std_regex.hpp. This
 * header is the same preset for the engine compiled into the library: including it adds
 * no standard library engine, so a program that wants pattern support without the
 * std::regex code size and backtracking can ask for it.
 *
 * The two engines are interchangeable as PatternMatcher values, which is what lets the
 * default be decided by measurement instead of by rewriting call sites. They do not agree
 * on every pattern. The built-in engine is code-point correct where std::regex is byte
 * oriented, and it does not implement lookaround or backreferences at all. The latter are
 * reported as unsupported rather than as invalid, and can be delegated to any other
 * matcher through the fallback hook.
 */

#pragma once

#include <cstddef>
#include <memory>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/detail/compiled_regex_table.hpp>
#include <oascpp/schema/detail/regex_compiler.hpp>
#include <oascpp/schema/detail/regex_matcher.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/validator.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::schema {

/**
 * @brief True when @p pattern is legal ECMA-262 as far as the built-in compiler can tell.
 *
 * A pattern using a construct the engine does not implement still counts as valid: it is
 * legal ECMA-262, it merely cannot be matched here, and a format check must not reject it.
 */
[[nodiscard]] inline bool is_valid_builtin_regex(std::string_view pattern) {
  return detail::compile_regex(pattern).status != detail::RegexCompileStatus::invalid;
}

/**
 * @brief Returns a matcher that compiles @p pattern on every call.
 * @note Prefer make_builtin_regex_matcher(const CompiledSchema&) in hot paths so each
 *       pattern is compiled once. An uncompilable or unimplemented pattern never matches.
 */
[[nodiscard]] inline PatternMatcher make_builtin_regex_matcher() {
  return [](std::string_view pattern, std::string_view candidate) {
    const detail::RegexCompileResult compiled = detail::compile_regex(pattern);
    if (compiled.status != detail::RegexCompileStatus::ok) {
      return false;
    }
    return detail::regex_search(compiled.program, candidate);
  };
}

/**
 * @brief Immutable table of compiled patterns, safe to share across threads.
 *
 * Construction compiles every pattern once and deduplicates identical text. Lookup goes
 * through the table's sorted id index; a pattern absent from the table is compiled on
 * demand instead of being reported as a non-match, so one matcher reused across several
 * schemas stays correct. Matching never allocates for a pattern already in the table.
 */
class CompiledBuiltinRegexTable {
 public:
  CompiledBuiltinRegexTable() = default;

  /** @brief Compiles every pattern and patternProperties expression in @p schema. */
  explicit CompiledBuiltinRegexTable(const CompiledSchema& schema) : table_(schema.patterns()) {}

  /** @brief Compiles an explicit list of patterns, skipping duplicates. */
  explicit CompiledBuiltinRegexTable(const std::vector<std::string_view>& patterns) : table_(patterns) {}

  /** @brief Number of distinct patterns held. */
  [[nodiscard]] std::size_t size() const noexcept { return table_.size(); }
  /** @brief True when no pattern has been added. */
  [[nodiscard]] bool empty() const noexcept { return table_.empty(); }

  /** @brief Matches @p candidate against @p pattern; absent patterns are compiled on demand. */
  [[nodiscard]] bool match(std::string_view pattern, std::string_view candidate) const {
    return match_with(pattern, candidate, PatternMatcher());
  }

  /**
   * @brief As match(), but delegates unsupported patterns to @p fallback when it is set.
   *
   * Delegation is what keeps a schema's meaning intact when it uses lookaround or a
   * backreference: the table is never asked to match something the engine cannot express,
   * it only reports that it cannot and hands the pair to a matcher that can.
   */
  [[nodiscard]] bool match_with(std::string_view pattern, std::string_view candidate,
                                const PatternMatcher& fallback) const {
    const detail::RegexId id = table_.find(pattern);
    if (id != detail::invalid_regex_id) {
      switch (table_.status(id)) {
        case detail::RegexCompileStatus::ok:
          return table_.matches(id, candidate);
        case detail::RegexCompileStatus::unsupported:
          return fallback ? fallback(pattern, candidate) : false;
        case detail::RegexCompileStatus::invalid:
          break;
      }
      return false;
    }
    const detail::RegexCompileResult compiled = detail::compile_regex(pattern);
    if (compiled.status == detail::RegexCompileStatus::ok) {
      return detail::regex_search(compiled.program, candidate);
    }
    if (compiled.status == detail::RegexCompileStatus::unsupported && fallback) {
      return fallback(pattern, candidate);
    }
    return false;
  }

  /** @brief Source text of every pattern the engine reports as unsupported, in table order. */
  [[nodiscard]] std::vector<std::string> unsupported_patterns() const {
    std::vector<std::string> result;
    for (std::size_t index = 0; index < table_.size(); ++index) {
      const detail::RegexId id = static_cast<detail::RegexId>(index);
      if (table_.status(id) == detail::RegexCompileStatus::unsupported) {
        result.emplace_back(table_.pattern(id));
      }
    }
    return result;
  }

  /** @brief Wraps a shared immutable copy of this table in a PatternMatcher. */
  [[nodiscard]] PatternMatcher into_matcher() && { return std::move(*this).into_matcher(PatternMatcher()); }

  /** @brief As into_matcher(), delegating unsupported patterns to @p fallback. */
  [[nodiscard]] PatternMatcher into_matcher(PatternMatcher fallback) && {
    auto shared = std::make_shared<const CompiledBuiltinRegexTable>(std::move(*this));
    return [table = std::move(shared), fallback = std::move(fallback)](std::string_view pattern,
                                                                       std::string_view candidate) {
      return table->match_with(pattern, candidate, fallback);
    };
  }

 private:
  detail::CompiledRegexTable table_;
};

/**
 * @brief Pre-compiles every pattern and patternProperties expression in @p schema into an
 *        immutable, lock-free PatternMatcher.
 */
[[nodiscard]] inline PatternMatcher make_builtin_regex_matcher(const CompiledSchema& schema,
                                                               PatternMatcher fallback = PatternMatcher()) {
  return CompiledBuiltinRegexTable(schema).into_matcher(std::move(fallback));
}

/** @brief Pre-compiles an explicit list of patterns into an immutable, lock-free matcher. */
[[nodiscard]] inline PatternMatcher make_builtin_regex_matcher(const std::vector<std::string_view>& patterns,
                                                               PatternMatcher fallback = PatternMatcher()) {
  return CompiledBuiltinRegexTable(patterns).into_matcher(std::move(fallback));
}

/**
 * @brief Returns ValidationOptions with the built-in engine and strict format assertions.
 *
 * These live here rather than in presets.hpp so that using the built-in engine never
 * includes <regex>. The overload taking a CompiledSchema compiles every pattern once, and
 * that is the one a hot path should hold.
 */
[[nodiscard]] inline ValidationOptions make_builtin_validation_options() {
  ValidationOptions options;
  options.pattern_matcher = make_builtin_regex_matcher();
  options.format_checker = make_default_format_checker(is_valid_builtin_regex);
  options.format_assertion = true;
  return options;
}

/** @brief As make_builtin_validation_options(), with the schema's patterns pre-compiled. */
[[nodiscard]] inline ValidationOptions make_builtin_validation_options(const CompiledSchema& schema) {
  ValidationOptions options;
  options.pattern_matcher = make_builtin_regex_matcher(schema);
  options.format_checker = make_default_format_checker(is_valid_builtin_regex);
  options.format_assertion = true;
  return options;
}

}  // namespace oascpp::schema
