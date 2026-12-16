/**
 * @file compiled_table.cpp
 * @brief Storage and lookup for CompiledTable.
 *
 * The table is built once per compiled schema, then read from every validation. Lookup
 * goes through a sorted index of ids so an identical pattern added twice keeps one
 * compiled program, and a schema with many overlapping patternProperties expressions
 * pays for the source text once.
 */

#include <algorithm>
#include <cstddef>
#include <oascpp/regex/detail/compiled_table.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::regex::detail {

CompiledTable::CompiledTable(const std::vector<std::string_view>& patterns) {
  entries_.reserve(patterns.size());
  for (const std::string_view pattern : patterns) {
    insert(pattern);
  }
  ensure_index();
}

RegexId CompiledTable::add(std::string_view pattern) {
  const RegexId inserted = insert(pattern);
  ensure_index();
  return inserted;
}

RegexId CompiledTable::insert(std::string_view pattern) {
  const RegexId existing = find(pattern);
  if (existing != invalid_regex_id) {
    return existing;
  }
  Entry entry;
  entry.pattern.assign(pattern);
  RegexCompileResult compiled = compile_regex(pattern);
  entry.program = std::move(compiled.program);
  entry.status = compiled.status;
  entry.error_offset = compiled.error_offset;
  entries_.push_back(std::move(entry));
  index_dirty_ = true;
  return static_cast<RegexId>(entries_.size() - 1);
}

RegexId CompiledTable::find(std::string_view pattern) const noexcept {
  if (entries_.empty()) {
    return invalid_regex_id;
  }
  if (!index_dirty_ && index_.size() == entries_.size()) {
    std::size_t low = 0;
    std::size_t high = index_.size();
    while (low < high) {
      const std::size_t middle = low + (high - low) / 2;
      const std::string_view text = entries_[index_[middle]].pattern;
      if (text == pattern) {
        return index_[middle];
      }
      if (text < pattern) {
        low = middle + 1;
      } else {
        high = middle;
      }
    }
    return invalid_regex_id;
  }
  // The index is rebuilt lazily, but a lookup must never allocate: a linear scan is
  // what a caller sees while the index is stale.
  for (std::size_t i = 0; i < entries_.size(); ++i) {
    if (entries_[i].pattern == pattern) {
      return static_cast<RegexId>(i);
    }
  }
  return invalid_regex_id;
}

const RegexProgram* CompiledTable::program(RegexId id) const noexcept {
  if (id >= entries_.size() || entries_[id].status != RegexCompileStatus::ok) {
    return nullptr;
  }
  return &entries_[id].program;
}

RegexCompileStatus CompiledTable::status(RegexId id) const noexcept {
  if (id >= entries_.size()) {
    return RegexCompileStatus::invalid;
  }
  return entries_[id].status;
}

std::size_t CompiledTable::error_offset(RegexId id) const noexcept {
  if (id >= entries_.size()) {
    return 0;
  }
  return entries_[id].error_offset;
}

std::string_view CompiledTable::pattern(RegexId id) const noexcept {
  if (id >= entries_.size()) {
    return {};
  }
  return entries_[id].pattern;
}

bool CompiledTable::matches(RegexId id, std::string_view candidate) const noexcept {
  const RegexProgram* compiled = program(id);
  return compiled != nullptr && regex_search(*compiled, candidate);
}

bool CompiledTable::matches(std::string_view pattern, std::string_view candidate) const noexcept {
  return matches(find(pattern), candidate);
}

void CompiledTable::rebuild_index() const {
  index_.clear();
  index_.reserve(entries_.size());
  for (std::size_t i = 0; i < entries_.size(); ++i) {
    index_.push_back(static_cast<RegexId>(i));
  }
  std::sort(index_.begin(), index_.end(),
            [this](RegexId left, RegexId right) { return entries_[left].pattern < entries_[right].pattern; });
  index_dirty_ = false;
}

void CompiledTable::ensure_index() const {
  if (!index_dirty_ && index_.size() == entries_.size()) {
    return;
  }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
  try {
    rebuild_index();
  } catch (...) {
    // Lookup stays correct without the index (find() falls back to a linear
    // scan), so an allocation failure only marks the index stale.
    index_.clear();
    index_dirty_ = true;
  }
#else
  rebuild_index();
#endif
}

}  // namespace oascpp::regex::detail
