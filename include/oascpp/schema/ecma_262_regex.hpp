/**
 * @file ecma_262_regex.hpp
 * @brief PatternMatcher backed by the built-in ECMA-262 linear-time engine.
 *
 * Validation uses this engine by default. Including this header adds no standard
 * library regex engine, so pattern support does not pull in <regex>, its code size,
 * or its backtracking behaviour.
 *
 * The two engines are interchangeable as PatternMatcher values. They do not agree on
 * every pattern. The ECMA-262 engine is code-point correct where std::regex is byte
 * oriented, and it does not implement lookaround or backreferences. The latter are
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
[[nodiscard]] inline bool is_valid_ecma_262_regex(std::string_view pattern) {
  return detail::compile_regex(pattern).status != detail::RegexCompileStatus::invalid;
}

/**
 * @brief Returns a matcher that compiles @p pattern on every call.
 * @note Prefer make_ecma_262_regex_matcher(const CompiledSchema&) in hot paths so each
 *       pattern is compiled once. An uncompilable or unimplemented pattern never matches.
 */
[[nodiscard]] inline PatternMatcher make_ecma_262_regex_matcher() {
  return [](std::string_view pattern, std::string_view candidate) {
    const detail::RegexCompileResult compiled = detail::compile_regex(pattern);
    if (compiled.status != detail::RegexCompileStatus::ok) {
      return false;
    }
    return detail::regex_search(compiled.program, candidate);
  };
}

/**
 * @brief Returns an evaluator that compiles @p pattern on every call and preserves
 *        unsupported or invalid evaluation as PatternMatchResult::unavailable.
 */
[[nodiscard]] inline PatternEvaluator make_ecma_262_regex_evaluator() {
  return [](std::string_view pattern, std::string_view candidate) {
    const detail::RegexCompileResult compiled = detail::compile_regex(pattern);
    if (compiled.status != detail::RegexCompileStatus::ok) {
      return PatternMatchResult::unavailable;
    }
    return detail::regex_search(compiled.program, candidate) ? PatternMatchResult::matched
                                                             : PatternMatchResult::not_matched;
  };
}

/** @brief Boolean and tri-state callbacks sharing one compiled pattern table. */
struct Ecma262RegexCallbacks {
  PatternMatcher matcher;
  PatternEvaluator evaluator;
};

/**
 * @brief Immutable table of compiled patterns, safe to share across threads.
 *
 * Construction compiles every pattern once and deduplicates identical text. Lookup goes
 * through the table's sorted id index; a pattern absent from the table is compiled on
 * demand instead of being reported as a non-match, so one matcher reused across several
 * schemas stays correct. Matching never allocates for a pattern already in the table.
 */
class CompiledEcma262RegexTable {
 public:
  CompiledEcma262RegexTable() : table_(std::make_shared<const detail::CompiledRegexTable>()) {}

  /** @brief Reuses the immutable regex table compiled with @p schema. */
  explicit CompiledEcma262RegexTable(const CompiledSchema& schema) : table_(schema.compiled_regex_table()) {}

  /** @brief Compiles an explicit list of patterns, skipping duplicates. */
  explicit CompiledEcma262RegexTable(const std::vector<std::string_view>& patterns)
      : table_(std::make_shared<const detail::CompiledRegexTable>(patterns)) {}

  /** @brief Number of distinct patterns held. */
  [[nodiscard]] std::size_t size() const noexcept { return table_->size(); }
  /** @brief True when no pattern has been added. */
  [[nodiscard]] bool empty() const noexcept { return table_->empty(); }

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
    return match_result_with(pattern, candidate, fallback) == PatternMatchResult::matched;
  }

  /**
   * @brief As match(), but keeps unavailable evaluation distinct from a non-match.
   *
   * Unsupported patterns are delegated to @p fallback when it is set. Without a fallback,
   * they are unavailable rather than false.
   */
  [[nodiscard]] PatternMatchResult match_result(std::string_view pattern, std::string_view candidate) const {
    return match_result_with(pattern, candidate, PatternMatcher());
  }

  /** @brief As match_result(), delegating unsupported patterns to @p fallback when set. */
  [[nodiscard]] PatternMatchResult match_result_with(std::string_view pattern, std::string_view candidate,
                                                     const PatternMatcher& fallback) const {
    const detail::RegexId id = table_->find(pattern);
    if (id != detail::invalid_regex_id) {
      switch (table_->status(id)) {
        case detail::RegexCompileStatus::ok:
          return table_->matches(id, candidate) ? PatternMatchResult::matched : PatternMatchResult::not_matched;
        case detail::RegexCompileStatus::unsupported:
          if (fallback) {
            return fallback(pattern, candidate) ? PatternMatchResult::matched : PatternMatchResult::not_matched;
          }
          return PatternMatchResult::unavailable;
        case detail::RegexCompileStatus::invalid:
          return PatternMatchResult::unavailable;
      }
      return PatternMatchResult::unavailable;
    }
    const detail::RegexCompileResult compiled = detail::compile_regex(pattern);
    if (compiled.status == detail::RegexCompileStatus::ok) {
      return detail::regex_search(compiled.program, candidate) ? PatternMatchResult::matched
                                                               : PatternMatchResult::not_matched;
    }
    if (compiled.status == detail::RegexCompileStatus::unsupported && fallback) {
      return fallback(pattern, candidate) ? PatternMatchResult::matched : PatternMatchResult::not_matched;
    }
    return PatternMatchResult::unavailable;
  }

  /** @brief Source text of every pattern the engine reports as unsupported, in table order. */
  [[nodiscard]] std::vector<std::string> unsupported_patterns() const {
    std::vector<std::string> result;
    for (std::size_t index = 0; index < table_->size(); ++index) {
      const detail::RegexId id = static_cast<detail::RegexId>(index);
      if (table_->status(id) == detail::RegexCompileStatus::unsupported) {
        result.emplace_back(table_->pattern(id));
      }
    }
    return result;
  }

  /** @brief Wraps a shared immutable copy of this table in a PatternMatcher. */
  [[nodiscard]] PatternMatcher into_matcher() && { return std::move(*this).into_matcher(PatternMatcher()); }

  /** @brief As into_matcher(), delegating unsupported patterns to @p fallback. */
  [[nodiscard]] PatternMatcher into_matcher(PatternMatcher fallback) && {
    return std::move(*this).into_callbacks(std::move(fallback)).matcher;
  }

  /** @brief Creates boolean and tri-state callbacks backed by one shared table. */
  [[nodiscard]] Ecma262RegexCallbacks into_callbacks(PatternMatcher fallback = PatternMatcher()) && {
    auto shared = std::make_shared<const CompiledEcma262RegexTable>(std::move(*this));
    PatternMatcher matcher = [table = shared, fallback](std::string_view pattern, std::string_view candidate) {
      return table->match_with(pattern, candidate, fallback);
    };
    PatternEvaluator evaluator = [table = std::move(shared), fallback = std::move(fallback)](
                                     std::string_view pattern, std::string_view candidate) {
      return table->match_result_with(pattern, candidate, fallback);
    };
    return Ecma262RegexCallbacks{std::move(matcher), std::move(evaluator)};
  }

  /** @brief Wraps a shared immutable copy of this table in a PatternEvaluator. */
  [[nodiscard]] PatternEvaluator into_evaluator() && { return std::move(*this).into_evaluator(PatternMatcher()); }

  /** @brief As into_evaluator(), delegating unsupported patterns to @p fallback. */
  [[nodiscard]] PatternEvaluator into_evaluator(PatternMatcher fallback) && {
    return std::move(*this).into_callbacks(std::move(fallback)).evaluator;
  }

 private:
  std::shared_ptr<const detail::CompiledRegexTable> table_;
};

/**
 * @brief Pre-compiles every pattern and patternProperties expression in @p schema into an
 *        immutable, lock-free PatternMatcher.
 */
[[nodiscard]] inline PatternMatcher make_ecma_262_regex_matcher(const CompiledSchema& schema,
                                                                PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(schema).into_matcher(std::move(fallback));
}

/** @brief Pre-compiles an explicit list of patterns into an immutable, lock-free matcher. */
[[nodiscard]] inline PatternMatcher make_ecma_262_regex_matcher(const std::vector<std::string_view>& patterns,
                                                                PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(patterns).into_matcher(std::move(fallback));
}

/** @brief Pre-compiles a schema into a tri-state PatternEvaluator. */
[[nodiscard]] inline PatternEvaluator make_ecma_262_regex_evaluator(const CompiledSchema& schema,
                                                                    PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(schema).into_evaluator(std::move(fallback));
}

/** @brief Pre-compiles an explicit pattern list into a tri-state PatternEvaluator. */
[[nodiscard]] inline PatternEvaluator make_ecma_262_regex_evaluator(const std::vector<std::string_view>& patterns,
                                                                    PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(patterns).into_evaluator(std::move(fallback));
}

/**
 * @brief Returns ValidationOptions with the built-in engine and strict format assertions.
 *
 * These live here so that using the ECMA-262 engine never
 * includes <regex>. The overload taking a CompiledSchema compiles every pattern once, and
 * that is the one a hot path should hold.
 */
[[nodiscard]] inline ValidationOptions make_ecma_262_validation_options() {
  ValidationOptions options;
  options.pattern_matcher = make_ecma_262_regex_matcher();
  options.pattern_evaluator = make_ecma_262_regex_evaluator();
  options.format_checker = make_default_format_checker(is_valid_ecma_262_regex);
  options.format_assertion = true;
  return options;
}

/** @brief As make_ecma_262_validation_options(), with the schema's regex table reused. */
[[nodiscard]] inline ValidationOptions make_ecma_262_validation_options(const CompiledSchema& schema,
                                                                        PatternMatcher fallback = PatternMatcher()) {
  ValidationOptions options;
  Ecma262RegexCallbacks callbacks = CompiledEcma262RegexTable(schema).into_callbacks(std::move(fallback));
  options.pattern_matcher = std::move(callbacks.matcher);
  options.pattern_evaluator = std::move(callbacks.evaluator);
  options.format_checker = make_default_format_checker(is_valid_ecma_262_regex);
  options.format_assertion = true;
  return options;
}

}  // namespace oascpp::schema
