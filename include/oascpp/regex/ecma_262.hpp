/**
 * @file ecma_262.hpp
 * @brief ECMA-262 compilation and matching through a linear-time engine.
 *
 * This header is independent of JSON Schema. Schema-specific callbacks and
 * validation presets live in <oascpp/schema/pattern.hpp>.
 */

#pragma once

#include <cstddef>
#include <memory>
#include <oascpp/regex/detail/compiled_table.hpp>
#include <oascpp/regex/detail/compiler.hpp>
#include <oascpp/regex/detail/matcher.hpp>
#include <oascpp/regex/match.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::regex {

/**
 * @brief True when @p pattern is legal ECMA-262 as far as the engine can tell.
 *
 * A pattern using a valid construct the engine does not implement still counts
 * as valid. Matching such a pattern returns MatchResult::unavailable.
 */
[[nodiscard]] inline bool is_valid_ecma_262(std::string_view pattern) {
  return detail::compile_regex(pattern).status != detail::RegexCompileStatus::invalid;
}

/** @brief Compatibility spelling for is_valid_ecma_262(). */
[[nodiscard]] inline bool is_valid_ecma_262_regex(std::string_view pattern) { return is_valid_ecma_262(pattern); }

/**
 * @brief Compiles and matches one pattern without retaining the compiled form.
 * @note Prefer CompiledEcma262Table in hot paths.
 */
[[nodiscard]] inline MatchResult match_ecma_262(std::string_view pattern, std::string_view candidate) {
  const detail::RegexCompileResult compiled = detail::compile_regex(pattern);
  if (compiled.status != detail::RegexCompileStatus::ok) {
    return MatchResult::unavailable;
  }
  return detail::regex_search(compiled.program, candidate) ? MatchResult::matched : MatchResult::not_matched;
}

/** @brief Boolean and tri-state callbacks sharing one compiled pattern table. */
struct Ecma262Callbacks {
  Matcher matcher;
  Evaluator evaluator;
};

/**
 * @brief Immutable table of compiled ECMA-262 patterns, safe to share across threads.
 *
 * Identical pattern text is compiled once. Patterns absent from the table are
 * compiled on demand. Matching a resident pattern performs no allocation.
 */
class CompiledEcma262Table {
 public:
  CompiledEcma262Table() : table_(std::make_shared<const detail::CompiledTable>()) {}

  explicit CompiledEcma262Table(const std::vector<std::string_view>& patterns)
      : table_(std::make_shared<const detail::CompiledTable>(patterns)) {}

  /** @brief Reuses a table owned by a higher-level compiled representation. */
  explicit CompiledEcma262Table(std::shared_ptr<const detail::CompiledTable> table) : table_(std::move(table)) {}

  /** @brief Number of distinct patterns held. */
  [[nodiscard]] std::size_t size() const noexcept { return table_->size(); }

  /** @brief True when no pattern is held. */
  [[nodiscard]] bool empty() const noexcept { return table_->empty(); }

  /** @brief Matches @p candidate against @p pattern without a fallback. */
  [[nodiscard]] bool match(std::string_view pattern, std::string_view candidate) const {
    return match_result(pattern, candidate) == MatchResult::matched;
  }

  /** @brief Matches @p candidate against @p pattern, delegating unsupported patterns. */
  [[nodiscard]] bool match_with(std::string_view pattern, std::string_view candidate, const Matcher& fallback) const {
    return match_result_with(pattern, candidate, fallback) == MatchResult::matched;
  }

  /** @brief Matches while preserving unavailable evaluation. */
  [[nodiscard]] MatchResult match_result(std::string_view pattern, std::string_view candidate) const {
    return match_result_with(pattern, candidate, Matcher());
  }

  /** @brief Matches while preserving unavailable evaluation and supporting fallback. */
  [[nodiscard]] MatchResult match_result_with(std::string_view pattern, std::string_view candidate,
                                              const Matcher& fallback) const {
    const detail::RegexId id = table_->find(pattern);
    if (id != detail::invalid_regex_id) {
      switch (table_->status(id)) {
        case detail::RegexCompileStatus::ok:
          return table_->matches(id, candidate) ? MatchResult::matched : MatchResult::not_matched;
        case detail::RegexCompileStatus::unsupported:
          if (fallback) {
            return fallback(pattern, candidate) ? MatchResult::matched : MatchResult::not_matched;
          }
          return MatchResult::unavailable;
        case detail::RegexCompileStatus::invalid:
          return MatchResult::unavailable;
      }
      return MatchResult::unavailable;
    }
    const detail::RegexCompileResult compiled = detail::compile_regex(pattern);
    if (compiled.status == detail::RegexCompileStatus::ok) {
      return detail::regex_search(compiled.program, candidate) ? MatchResult::matched : MatchResult::not_matched;
    }
    if (compiled.status == detail::RegexCompileStatus::unsupported && fallback) {
      return fallback(pattern, candidate) ? MatchResult::matched : MatchResult::not_matched;
    }
    return MatchResult::unavailable;
  }

  /** @brief Source text of every unsupported pattern, in table order. */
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

  /** @brief Wraps a shared immutable copy of this table in a Matcher. */
  [[nodiscard]] Matcher into_matcher() && { return std::move(*this).into_matcher(Matcher()); }

  /** @brief As into_matcher(), delegating unsupported patterns to @p fallback. */
  [[nodiscard]] Matcher into_matcher(Matcher fallback) && {
    return std::move(*this).into_callbacks(std::move(fallback)).matcher;
  }

  /** @brief Creates boolean and tri-state callbacks backed by one shared table. */
  [[nodiscard]] Ecma262Callbacks into_callbacks(Matcher fallback = Matcher()) && {
    auto shared = std::make_shared<const CompiledEcma262Table>(std::move(*this));
    Matcher matcher = [table = shared, fallback](std::string_view pattern, std::string_view candidate) {
      return table->match_with(pattern, candidate, fallback);
    };
    Evaluator evaluator = [table = std::move(shared), fallback = std::move(fallback)](std::string_view pattern,
                                                                                      std::string_view candidate) {
      return table->match_result_with(pattern, candidate, fallback);
    };
    return Ecma262Callbacks{std::move(matcher), std::move(evaluator)};
  }

  /** @brief Wraps a shared immutable copy of this table in an Evaluator. */
  [[nodiscard]] Evaluator into_evaluator() && { return std::move(*this).into_evaluator(Matcher()); }

  /** @brief As into_evaluator(), delegating unsupported patterns to @p fallback. */
  [[nodiscard]] Evaluator into_evaluator(Matcher fallback) && {
    return std::move(*this).into_callbacks(std::move(fallback)).evaluator;
  }

  /** @brief Shared compiled table, for higher-level adapters that reuse it. */
  [[nodiscard]] const std::shared_ptr<const detail::CompiledTable>& table() const noexcept { return table_; }

 private:
  std::shared_ptr<const detail::CompiledTable> table_;
};

/** @brief Compiles on every match. */
[[nodiscard]] inline Matcher make_ecma_262_matcher() {
  return [](std::string_view pattern, std::string_view candidate) {
    return match_ecma_262(pattern, candidate) == MatchResult::matched;
  };
}

/** @brief Compiles on every match and preserves unavailable evaluation. */
[[nodiscard]] inline Evaluator make_ecma_262_evaluator() {
  return [](std::string_view pattern, std::string_view candidate) { return match_ecma_262(pattern, candidate); };
}

/** @brief Precompiles an explicit list of patterns into a Matcher. */
[[nodiscard]] inline Matcher make_ecma_262_matcher(const std::vector<std::string_view>& patterns,
                                                   Matcher fallback = Matcher()) {
  return CompiledEcma262Table(patterns).into_matcher(std::move(fallback));
}

/** @brief Precompiles an explicit list of patterns into an Evaluator. */
[[nodiscard]] inline Evaluator make_ecma_262_evaluator(const std::vector<std::string_view>& patterns,
                                                       Matcher fallback = Matcher()) {
  return CompiledEcma262Table(patterns).into_evaluator(std::move(fallback));
}

}  // namespace oascpp::regex
