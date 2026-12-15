/**
 * @file pattern.hpp
 * @brief JSON Schema adapters for the engines in <oascpp/regex/>.
 *
 * The regex module owns compilation, matching and engine-independent callbacks.
 * This header maps those capabilities to ValidationOptions and compiled schemas.
 */

#pragma once

#include <cstddef>
#include <oascpp/regex/ecma_262.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/validator.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::schema {

/** @brief Compatibility spelling for the engine-independent ECMA-262 syntax check. */
[[nodiscard]] inline bool is_valid_ecma_262_regex(std::string_view pattern) {
  return regex::is_valid_ecma_262(pattern);
}

/** @brief Boolean and tri-state callbacks sharing one compiled pattern table. */
using Ecma262RegexCallbacks = regex::Ecma262Callbacks;

/** @brief Schema-bound wrapper around a reusable compiled ECMA-262 table. */
class CompiledEcma262RegexTable {
 public:
  CompiledEcma262RegexTable() = default;

  /** @brief Reuses the immutable table owned by @p schema. */
  explicit CompiledEcma262RegexTable(const CompiledSchema& schema) : table_(schema.compiled_regex_table()) {}

  /** @brief Compiles an explicit list of patterns, skipping duplicates. */
  explicit CompiledEcma262RegexTable(const std::vector<std::string_view>& patterns) : table_(patterns) {}

  [[nodiscard]] std::size_t size() const noexcept { return table_.size(); }
  [[nodiscard]] bool empty() const noexcept { return table_.empty(); }

  [[nodiscard]] bool match(std::string_view pattern, std::string_view candidate) const {
    return table_.match(pattern, candidate);
  }

  [[nodiscard]] bool match_with(std::string_view pattern, std::string_view candidate,
                                const PatternMatcher& fallback) const {
    return table_.match_with(pattern, candidate, fallback);
  }

  [[nodiscard]] PatternMatchResult match_result(std::string_view pattern, std::string_view candidate) const {
    return table_.match_result(pattern, candidate);
  }

  [[nodiscard]] PatternMatchResult match_result_with(std::string_view pattern, std::string_view candidate,
                                                     const PatternMatcher& fallback) const {
    return table_.match_result_with(pattern, candidate, fallback);
  }

  [[nodiscard]] std::vector<std::string> unsupported_patterns() const { return table_.unsupported_patterns(); }

  [[nodiscard]] PatternMatcher into_matcher() && { return std::move(table_).into_matcher(); }

  [[nodiscard]] PatternMatcher into_matcher(PatternMatcher fallback) && {
    return std::move(table_).into_matcher(std::move(fallback));
  }

  [[nodiscard]] Ecma262RegexCallbacks into_callbacks(PatternMatcher fallback = PatternMatcher()) && {
    return std::move(table_).into_callbacks(std::move(fallback));
  }

  [[nodiscard]] PatternEvaluator into_evaluator() && { return std::move(table_).into_evaluator(); }

  [[nodiscard]] PatternEvaluator into_evaluator(PatternMatcher fallback) && {
    return std::move(table_).into_evaluator(std::move(fallback));
  }

 private:
  regex::CompiledEcma262Table table_;
};

/** @brief Returns a per-call ECMA-262 matcher. */
[[nodiscard]] inline PatternMatcher make_ecma_262_regex_matcher() { return regex::make_ecma_262_matcher(); }

/** @brief Returns a per-call ECMA-262 evaluator that preserves unavailable results. */
[[nodiscard]] inline PatternEvaluator make_ecma_262_regex_evaluator() { return regex::make_ecma_262_evaluator(); }

/** @brief Returns a matcher backed by @p schema's precompiled regex table. */
[[nodiscard]] inline PatternMatcher make_ecma_262_regex_matcher(const CompiledSchema& schema,
                                                                PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(schema).into_matcher(std::move(fallback));
}

/** @brief Precompiles an explicit pattern list into a matcher. */
[[nodiscard]] inline PatternMatcher make_ecma_262_regex_matcher(const std::vector<std::string_view>& patterns,
                                                                PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(patterns).into_matcher(std::move(fallback));
}

/** @brief Returns an evaluator backed by @p schema's precompiled regex table. */
[[nodiscard]] inline PatternEvaluator make_ecma_262_regex_evaluator(const CompiledSchema& schema,
                                                                    PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(schema).into_evaluator(std::move(fallback));
}

/** @brief Precompiles an explicit pattern list into an evaluator. */
[[nodiscard]] inline PatternEvaluator make_ecma_262_regex_evaluator(const std::vector<std::string_view>& patterns,
                                                                    PatternMatcher fallback = PatternMatcher()) {
  return CompiledEcma262RegexTable(patterns).into_evaluator(std::move(fallback));
}

/** @brief Returns ValidationOptions with the ECMA-262 engine and strict format assertions. */
[[nodiscard]] inline ValidationOptions make_ecma_262_validation_options() {
  ValidationOptions options;
  options.pattern_matcher = make_ecma_262_regex_matcher();
  options.pattern_evaluator = make_ecma_262_regex_evaluator();
  options.format_evaluator = make_default_format_evaluator(regex::is_valid_ecma_262);
  options.format_assertion = true;
  return options;
}

/** @brief As make_ecma_262_validation_options(), reusing @p schema's regex table. */
[[nodiscard]] inline ValidationOptions make_ecma_262_validation_options(const CompiledSchema& schema,
                                                                        PatternMatcher fallback = PatternMatcher()) {
  ValidationOptions options;
  Ecma262RegexCallbacks callbacks = CompiledEcma262RegexTable(schema).into_callbacks(std::move(fallback));
  options.pattern_matcher = std::move(callbacks.matcher);
  options.pattern_evaluator = std::move(callbacks.evaluator);
  options.format_evaluator = make_default_format_evaluator(regex::is_valid_ecma_262);
  options.format_assertion = true;
  return options;
}

}  // namespace oascpp::schema
