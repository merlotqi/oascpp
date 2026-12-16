/**
 * @file compiled_table.hpp
 * @brief Immutable, shareable store of compiled patterns keyed by their source text.
 *
 * A higher-level representation can build one table from all patterns it owns.
 * Building it once turns repeated matching into a lookup, and the RegexId
 * indirection lets compiled data refer to a pattern directly.
 */

#pragma once

#include <cstddef>
#include <oascpp/regex/detail/compiler.hpp>
#include <oascpp/regex/detail/matcher.hpp>
#include <oascpp/regex/detail/program.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp::regex::detail {

/**
 * @brief Append-only store of compiled patterns.
 *
 * Ids are assigned in insertion order and never move, so a compiled graph can record
 * a RegexId and rely on it for the lifetime of the table. Identical pattern text is
 * compiled once and shares one id, which is what makes overlapping pattern and
 * patternProperties keywords cheap.
 */
class CompiledTable {
 public:
  CompiledTable() = default;

  /** @brief Compiles every pattern in patterns, skipping duplicates. */
  explicit CompiledTable(const std::vector<std::string_view>& patterns);

  /** @brief Compiles pattern and returns its id, or the id of an identical pattern. */
  RegexId add(std::string_view pattern);

  /** @brief Number of distinct patterns held. */
  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
  /** @brief True when no pattern has been added. */
  [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

  /** @brief Id of pattern, or invalid_regex_id when it was never added. */
  [[nodiscard]] RegexId find(std::string_view pattern) const noexcept;

  /** @brief Program for id, or nullptr when id is not in the table. */
  [[nodiscard]] const RegexProgram* program(RegexId id) const noexcept;

  /** @brief Compile status recorded for id. */
  [[nodiscard]] RegexCompileStatus status(RegexId id) const noexcept;

  /** @brief Byte offset of the compile error recorded for id, if any. */
  [[nodiscard]] std::size_t error_offset(RegexId id) const noexcept;

  /** @brief Source text of id, or an empty view when id is not in the table. */
  [[nodiscard]] std::string_view pattern(RegexId id) const noexcept;

  /** @brief Matches candidate against the pattern id refers to. */
  [[nodiscard]] bool matches(RegexId id, std::string_view candidate) const noexcept;

  /** @brief Matches candidate against pattern, compiling nothing. */
  [[nodiscard]] bool matches(std::string_view pattern, std::string_view candidate) const noexcept;

 private:
  void ensure_index() const;
  void rebuild_index() const;
  RegexId insert(std::string_view pattern);

  struct Entry {
    std::string pattern;
    RegexProgram program;
    RegexCompileStatus status = RegexCompileStatus::invalid;
    std::size_t error_offset = 0;
  };

  std::vector<Entry> entries_;
  // Sorted ids, so lookup is a binary search over the entries' texts. Ids rather than
  // string_views stay valid when entries_ reallocates.
  mutable std::vector<RegexId> index_;
  mutable bool index_dirty_ = false;
};

}  // namespace oascpp::regex::detail
