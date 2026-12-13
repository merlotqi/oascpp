/**
 * @file value.hpp
 * @brief Core parser-independent value model: an owning arena and borrowed views.
 *
 * A ParsedDocument owns one flat node arena; a ValueView is a two-field,
 * trivially copyable view into it. Every layer above this one works exclusively
 * with ValueView, so JSON backends only have to build an arena.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#if (defined(_MSVC_LANG) && _MSVC_LANG < 201703L) || (!defined(_MSVC_LANG) && __cplusplus < 201703L)
#error "oascpp requires C++17 or later"
#endif

namespace oascpp {

enum class ValueType : std::uint8_t {
  null_value = 0,
  boolean = 1,
  integer = 2,
  real = 3,
  string = 4,
  array = 5,
  object = 6,
};

[[nodiscard]] constexpr std::string_view to_string(ValueType type) noexcept {
  switch (type) {
    case ValueType::null_value:
      return "null";
    case ValueType::boolean:
      return "boolean";
    case ValueType::integer:
      return "integer";
    case ValueType::real:
      return "real";
    case ValueType::string:
      return "string";
    case ValueType::array:
      return "array";
    case ValueType::object:
      return "object";
  }
  return "unknown";
}

/**
 * @brief Unified numeric view that never silently truncates.
 * @note Integers wider than int64 keep is_unsigned set and stay exact in
 *       as_unsigned; as_signed is then zero. Real values live in as_real.
 */
struct NumberView {
  bool is_integer = false;
  bool is_unsigned = false;
  std::int64_t as_signed = 0;
  std::uint64_t as_unsigned = 0;
  double as_real = 0.0;
};

namespace detail {

enum class NumberOrder : std::int8_t {
  less = -1,
  equal = 0,
  greater = 1,
  unordered = 2,
};

[[nodiscard]] NumberOrder compare_numbers(const NumberView& lhs, const NumberView& rhs) noexcept;

// Node flags. `unsigned` marks integers that only fit uint64; `indexed` marks an
// object whose children also appear, sorted by member name, in
// ParsedDocument::member_index_ so that find() can binary-search instead of scan.
enum NodeFlags : std::uint8_t {
  node_flag_none = 0,
  node_flag_unsigned = 1u << 0,
  node_flag_indexed = 1u << 1,
};

// Flat arena node. Reachable from adapters, but not part of the stable API.
struct Node {
  ValueType type = ValueType::null_value;
  std::uint8_t flags = node_flag_none;
  std::uint32_t key_off = 0;
  std::uint32_t key_len = 0;
  std::uint32_t child_off = 0;
  std::uint32_t child_count = 0;
  std::uint32_t text_off = 0;
  std::uint32_t text_len = 0;
  // Offset of this object's sorted child ids in ParsedDocument::member_index_.
  // Only meaningful when node_flag_indexed is set; occupies the word that would
  // otherwise be tail padding, so Node stays 40 bytes on LP64.
  std::uint32_t index_off = 0;
  std::uint64_t scalar = 0;
};

[[nodiscard]] double decode_double(std::uint64_t bits) noexcept;
[[nodiscard]] std::uint64_t encode_double(double value) noexcept;
[[nodiscard]] std::int64_t decode_signed(std::uint64_t bits) noexcept;

}  // namespace detail

class ValueView;
class DocumentBuilder;

/**
 * @brief Owning flat arena for one parsed JSON or YAML document.
 * @note Moving the document is safe for existing views; mutating it while a view exists is not.
 */
class ParsedDocument {
 public:
  ParsedDocument() = default;

  [[nodiscard]] ValueView root() const noexcept;

  [[nodiscard]] std::size_t node_count() const noexcept;
  [[nodiscard]] bool empty() const noexcept;

 private:
  friend class ValueView;
  friend class DocumentBuilder;

  std::vector<detail::Node> nodes_;
  std::vector<std::uint32_t> children_;
  // Sorted child ids of every object large enough to be worth indexing; objects
  // slice this array by (index_off, child_count). Empty for small documents.
  std::vector<std::uint32_t> member_index_;
  std::vector<char> chars_;
};

/**
 * @brief Borrowed view of one arena node.
 * @note Valid while the owning ParsedDocument is alive; moving the document is fine,
 *       mutating it while a view exists is not.
 */
class ValueView {
 public:
  constexpr ValueView() noexcept = default;

  /**
   * @brief Constructs a view from a document and arena index.
   * @note @p doc must outlive the view.
   */
  constexpr ValueView(const ParsedDocument* doc, std::uint32_t index) noexcept : doc_(doc), index_(index) {}

  [[nodiscard]] bool valid() const noexcept;

  /** @brief Arena index, stable for the document lifetime and usable as a memoisation key. */
  [[nodiscard]] std::uint32_t index() const noexcept { return index_; }

  [[nodiscard]] ValueType type() const noexcept { return valid() ? node().type : ValueType::null_value; }

  [[nodiscard]] bool is_null() const noexcept { return type() == ValueType::null_value; }
  [[nodiscard]] bool is_boolean() const noexcept { return type() == ValueType::boolean; }
  [[nodiscard]] bool is_integer() const noexcept { return type() == ValueType::integer; }
  [[nodiscard]] bool is_real() const noexcept { return type() == ValueType::real; }
  [[nodiscard]] bool is_number() const noexcept { return type() == ValueType::integer || type() == ValueType::real; }
  [[nodiscard]] bool is_string() const noexcept { return type() == ValueType::string; }
  [[nodiscard]] bool is_array() const noexcept { return type() == ValueType::array; }
  [[nodiscard]] bool is_object() const noexcept { return type() == ValueType::object; }
  [[nodiscard]] bool is_container() const noexcept { return type() == ValueType::array || type() == ValueType::object; }

  // Preconditions are documented rather than enforced: callers check type()
  // first. Accessors on a mismatched type return a zero value.
  [[nodiscard]] bool as_boolean() const noexcept;
  [[nodiscard]] std::int64_t as_integer() const noexcept;
  [[nodiscard]] double as_double() const noexcept;
  [[nodiscard]] NumberView as_number() const noexcept;
  [[nodiscard]] std::string_view as_string() const noexcept;

  /** @brief Member name when reached by iterating an object; empty at the root and for array elements. */
  [[nodiscard]] std::string_view key() const noexcept;

  [[nodiscard]] std::size_t size() const noexcept;
  [[nodiscard]] bool empty() const noexcept;

  /**
   * @brief Returns the array element at @p index.
   * @return An invalid view when out of range or not an array.
   */
  [[nodiscard]] ValueView at(std::size_t index) const noexcept;

  /**
   * @brief Looks up the object member named @p key_name.
   * @return An invalid view when absent or not an object.
   * @note Objects with more than a handful of members carry a sorted key index
   *       built in DocumentBuilder::finish() and are searched in O(log n);
   *       smaller ones are scanned linearly, which is faster at that size.
   */
  [[nodiscard]] ValueView find(std::string_view key_name) const noexcept;

  [[nodiscard]] bool contains(std::string_view key_name) const noexcept;

  class Iterator;

  /**
   * @brief Iterators over array elements or object members.
   * @note For objects use key() on the yielded view. Both are empty for non-containers.
   */
  [[nodiscard]] Iterator begin() const noexcept;
  [[nodiscard]] Iterator end() const noexcept;

  /** @brief Structural equality; numbers compare numerically, so 1 == 1.0. */
  friend bool operator==(const ValueView& lhs, const ValueView& rhs) noexcept;
  friend bool operator!=(const ValueView& lhs, const ValueView& rhs) noexcept;

 private:
  [[nodiscard]] const detail::Node& node() const noexcept;
  [[nodiscard]] ValueView child_at(std::size_t position) const noexcept;

  const ParsedDocument* doc_ = nullptr;
  std::uint32_t index_ = 0;
};

/**
 * @brief Forward iterator over the children of a container.
 * @note Holds the parent view plus a position, so it stays valid exactly as long as the parent does.
 */
class ValueView::Iterator {
 public:
  Iterator() noexcept = default;
  Iterator(ValueView container, std::size_t position) noexcept : container_(container), position_(position) {}

  [[nodiscard]] ValueView operator*() const noexcept { return container_.child_at(position_); }

  Iterator& operator++() noexcept {
    ++position_;
    return *this;
  }

  friend bool operator==(const Iterator& lhs, const Iterator& rhs) noexcept {
    return lhs.container_ == rhs.container_ && lhs.position_ == rhs.position_;
  }
  friend bool operator!=(const Iterator& lhs, const Iterator& rhs) noexcept { return !(lhs == rhs); }

 private:
  ValueView container_;
  std::size_t position_ = 0;
};

/**
 * @brief JSON structural equality: numbers compare numerically, so 1 == 1.0.
 * @note This is the equality used by enum, const and uniqueItems.
 */
[[nodiscard]] bool deep_equal(const ValueView& lhs, const ValueView& rhs) noexcept;

}  // namespace oascpp
