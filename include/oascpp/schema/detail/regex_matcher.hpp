/**
 * @file regex_matcher.hpp
 * @brief Linear-time matcher for a compiled RegexProgram.
 *
 * The matcher is a Thompson NFA simulation over code points. Its running time is
 * bounded by O(code points * instructions): there is no backtracking, so a nested
 * quantifier cannot turn one failing candidate into exponential work. Every thread
 * of the simulation is visited at most once per input position, which is what makes
 * the bound hold.
 *
 * All scratch space is thread_local, so matching is const, allocation-free after the
 * first call, and safe to run concurrently from any number of threads.
 */

#pragma once

#include <oascpp/schema/detail/regex_program.hpp>
#include <string_view>

namespace oascpp::schema::detail {

/**
 * @brief Searches candidate for any match of program.
 *
 * This is the JSON Schema reading of pattern: the pattern is unanchored unless it
 * says otherwise, so a match anywhere in the string succeeds. An invalid or empty
 * program matches nothing rather than throwing.
 */
[[nodiscard]] bool regex_search(const RegexProgram& program, std::string_view candidate) noexcept;

/** @brief Stateless facade over regex_search for call sites that prefer an object. */
class RegexMatcher {
 public:
  [[nodiscard]] bool matches(const RegexProgram& program, std::string_view candidate) const noexcept {
    return regex_search(program, candidate);
  }
};

}  // namespace oascpp::schema::detail
