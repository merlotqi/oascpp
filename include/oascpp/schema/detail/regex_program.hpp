/**
 * @file regex_program.hpp
 * @brief Compiled form of one ECMA-262 pattern for the built-in linear-time engine.
 *
 * Schema pattern handling needs two properties the C++ standard library does not
 * offer together: code-point semantics and a linear match time. A backtracking
 * engine fails the second (a plain a+$ degrades to quadratic on a non-match) and a
 * byte-oriented one fails the first. Compiling a pattern into the plain data below
 * gives both: the matcher walks an NFA simulation whose cost is O(text * states)
 * regardless of how the pattern is written, and every instruction speaks code points.
 *
 * A compiled program is immutable after compile_regex() returns, so one table can be
 * shared by any number of threads. Matching allocates nothing and throws nothing.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace oascpp::schema::detail {

/** @brief Handle the compiled graph stores to reference one compiled pattern. */
using RegexId = std::uint32_t;

/** @brief Value that never names a pattern. */
inline constexpr RegexId invalid_regex_id = static_cast<RegexId>(-1);

/** @brief Largest Unicode scalar value; the domain of every character class. */
inline constexpr std::uint32_t max_code_point = 0x10FFFFu;

/** @brief Largest pattern accepted by the built-in compiler, in UTF-8 bytes. */
inline constexpr std::size_t max_regex_pattern_bytes = 65536;

/** @brief Upper bound on syntax-tree nodes produced for one pattern. */
inline constexpr std::size_t max_regex_nodes = 16384;

/** @brief Upper bound on nested parenthesized expressions. */
inline constexpr std::size_t max_regex_depth = 128;

/** @brief Upper bound on intervals collected for one character class. */
inline constexpr std::size_t max_regex_class_ranges = 16384;

/** @brief Upper bound on syntax-tree visits performed while emitting bytecode. */
inline constexpr std::size_t max_regex_compile_steps = 100000;

/**
 * @brief Upper bound on emitted instructions.
 *
 * Bounded repetition is expanded, so (a{1000}){1000} would otherwise ask for a
 * million instructions from a 14-byte pattern. The limit keeps compile time, table
 * size and the matcher's visited bitmap bounded for hostile schemas.
 */
inline constexpr std::size_t max_regex_instructions = 4096;

/** @brief Instruction set of the NFA. */
enum class RegexOp : std::uint8_t {
  /** @brief Success: the pattern matched. */
  match = 0,
  /** @brief Consume one code point equal to arg. */
  character,
  /** @brief Consume one code point contained in class arg. */
  character_class,
  /** @brief Consume one code point that is not a line terminator (dot). */
  any,
  /** @brief Continue at a or b; both branches are explored. */
  split,
  /** @brief Continue at a. */
  jump,
  /** @brief Assert the current position is the start of the text. */
  assert_begin,
  /** @brief Assert the current position is the end of the text. */
  assert_end,
  /** @brief Assert a word boundary (ASCII word character on exactly one side). */
  assert_word_boundary,
  /** @brief Assert the absence of a word boundary. */
  assert_not_word_boundary,
};

/** @brief One NFA instruction; a, b and arg are interpreted per op. */
struct RegexInsn {
  RegexOp op = RegexOp::match;
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  std::uint32_t arg = 0;
};

/** @brief Inclusive code-point interval. */
struct RegexRange {
  std::uint32_t first = 0;
  std::uint32_t last = 0;
};

/**
 * @brief One character class as a sorted, disjoint interval table plus an ASCII bitmap.
 *
 * Most schema patterns only ever test ASCII, and the bitmap answers that case with a
 * shift and a mask instead of a binary search. The interval table answers everything
 * else, including the code-point ranges of the Unicode properties.
 */
struct RegexClass {
  /** @brief Intervals sorted by first, with adjacent intervals merged. */
  std::vector<RegexRange> ranges;
  /** @brief Bit i set when the class contains code point i, for i below 128. */
  std::array<std::uint64_t, 2> ascii{};

  /** @brief True when the class accepts code_point. */
  [[nodiscard]] bool contains(std::uint32_t code_point) const noexcept;
};

/** @brief A pattern compiled to flat bytecode, ready to be matched. */
struct RegexProgram {
  /** @brief Instructions; execution starts at index 0 and ends at a match. */
  std::vector<RegexInsn> code;
  /** @brief Interval tables referenced by character_class instructions. */
  std::vector<RegexClass> classes;
  /**
   * @brief Fewest code points any match can consume.
   *
   * A shorter candidate cannot match, which lets the matcher reject it without
   * starting the simulation.
   */
  std::uint32_t min_length = 0;
  /** @brief True when the only possible match start is offset 0. */
  bool start_anchored = false;
  /** @brief True when the program is executable. */
  bool valid = false;
};

}  // namespace oascpp::schema::detail
