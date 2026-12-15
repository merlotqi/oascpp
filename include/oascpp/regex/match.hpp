/**
 * @file match.hpp
 * @brief Engine-independent callbacks and result types for regular expression matching.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <string_view>

namespace oascpp::regex {

/** @brief Result of evaluating one pattern against one string. */
enum class MatchResult : std::uint8_t {
  /** @brief The pattern matched. */
  matched = 0,
  /** @brief The pattern was evaluated and did not match. */
  not_matched,
  /** @brief The pattern could not be evaluated completely. */
  unavailable,
};

/** @brief Boolean matcher callback, called as (pattern, candidate). */
using Matcher = std::function<bool(std::string_view, std::string_view)>;

/** @brief Tri-state matcher callback that preserves unavailable evaluation. */
using Evaluator = std::function<MatchResult(std::string_view, std::string_view)>;

}  // namespace oascpp::regex
