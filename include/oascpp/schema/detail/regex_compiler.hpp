/**
 * @file regex_compiler.hpp
 * @brief Compiles an ECMA-262 pattern into a RegexProgram.
 *
 * Compilation reports three outcomes instead of two. invalid means the text is not
 * an ECMA-262 pattern at all (an unclosed group, a dangling quantifier). unsupported
 * means the text is a legal pattern that this engine deliberately does not implement
 * (lookaround, backreferences). Keeping the two apart is what lets a caller treat an
 * unsupported pattern as "cannot verify" rather than as "never matches", which would
 * silently turn a schema into a reject-everything rule.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <oascpp/schema/detail/regex_program.hpp>

namespace oascpp::schema::detail {

/** @brief Result of compiling one pattern. */
enum class RegexCompileStatus : std::uint8_t {
  /** @brief The pattern compiled and can be matched. */
  ok = 0,
  /** @brief The text is not a valid ECMA-262 pattern. */
  invalid,
  /**
   * @brief The text is valid ECMA-262, but uses a construct this engine does not implement.
   *
   * Backreferences and lookaround land here, as does ECMAScript u-mode-only syntax.
   * A caller that needs exact semantics must fall back to a pattern hook rather than
   * treat the pattern as failing.
   */
  unsupported,
};

/** @brief Outcome of compile_regex(), with the byte offset and a static reason. */
struct RegexCompileResult {
  RegexCompileStatus status = RegexCompileStatus::invalid;
  RegexProgram program;
  /** @brief Byte offset in the pattern where the problem was found. */
  std::size_t error_offset = 0;
  /** @brief Static, human-readable explanation; never empty on failure. */
  const char* reason = "";
};

/**
 * @brief Compiles pattern into a RegexProgram.
 *
 * The supported syntax is the ECMA-262 subset that schema patterns use in practice:
 * literals, character classes and ranges, d w s and their negations, the Unicode
 * property escapes, dot, anchors, word boundaries, alternation, groups (capturing
 * groups are compiled as non-capturing because no match position is ever reported),
 * and the quantifiers star plus question and the braced forms, in greedy or lazy
 * form (laziness cannot change whether a match exists, so both compile alike).
 */
[[nodiscard]] RegexCompileResult compile_regex(std::string_view pattern);

}  // namespace oascpp::schema::detail
