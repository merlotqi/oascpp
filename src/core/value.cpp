/**
 * @file value.cpp
 * @brief Arena accessors and the one number ordering used by the whole library.
 *
 * Two unrelated concerns share this file because both are pure functions over
 * the arena. ValueView is a noexcept accessor: it never throws and returns an
 * invalid view for a wrong type, a missing key or an out-of-range index, so
 * callers can chain lookups without error handling. compare_numbers() is the
 * single ordering behind numeric bounds, enum/const equality, uniqueItems and
 * schema default checks; it compares integer parts directly and never widens an
 * int64 to double, which would lose precision above 2^53.
 */

#include <cmath>
#include <cstring>
#include <limits>
#include <oascpp/detail/small_vector.hpp>
#include <oascpp/value.hpp>
#include <utility>

namespace oascpp {
namespace detail {

namespace {

NumberOrder compare_signed_real(std::int64_t integer, double real) noexcept {
  if (std::isnan(real)) {
    return NumberOrder::unordered;
  }
  // Converting a double at or beyond the int64 range to int64 is undefined
  // behaviour, so settle those cases before the cast.
  if (real >= 0x1p63) {
    return NumberOrder::less;
  }
  if (real < -0x1p63) {
    return NumberOrder::greater;
  }

  // Compare integer parts first, then the fractional remainder; converting
  // both to double would lose precision for large int64 values.
  const std::int64_t real_integer = static_cast<std::int64_t>(real);
  if (integer < real_integer) {
    return NumberOrder::less;
  }
  if (integer > real_integer) {
    return NumberOrder::greater;
  }
  if (real > static_cast<double>(real_integer)) {
    return NumberOrder::less;
  }
  if (real < static_cast<double>(real_integer)) {
    return NumberOrder::greater;
  }
  return NumberOrder::equal;
}

NumberOrder compare_unsigned_real(std::uint64_t integer, double real) noexcept {
  if (std::isnan(real)) {
    return NumberOrder::unordered;
  }
  if (real < 0.0) {
    return NumberOrder::greater;
  }
  if (real >= 0x1p64) {
    return NumberOrder::less;
  }

  // Same guard as the signed path: only values strictly inside the uint64
  // range may be cast, otherwise the conversion is undefined behaviour.
  const std::uint64_t real_integer = static_cast<std::uint64_t>(real);
  if (integer < real_integer) {
    return NumberOrder::less;
  }
  if (integer > real_integer) {
    return NumberOrder::greater;
  }
  if (real > static_cast<double>(real_integer)) {
    return NumberOrder::less;
  }
  if (real < static_cast<double>(real_integer)) {
    return NumberOrder::greater;
  }
  return NumberOrder::equal;
}

NumberOrder reverse(NumberOrder order) noexcept {
  // Only used for the asymmetric integer/real dispatch below: the helper always
  // compares "integer on the left", so the mirrored call must flip the result.
  if (order == NumberOrder::less) {
    return NumberOrder::greater;
  }
  if (order == NumberOrder::greater) {
    return NumberOrder::less;
  }
  return order;
}

}  // namespace

NumberOrder compare_numbers(const NumberView& lhs, const NumberView& rhs) noexcept {
  // Four-way dispatch, most precise path first: integer/integer stays exact,
  // integer/real defers to the guarded helpers above, real/real is a plain
  // double compare with NaN mapped to `unordered` rather than to `equal`.
  if (lhs.is_integer && rhs.is_integer) {
    if (!lhs.is_unsigned && !rhs.is_unsigned) {
      if (lhs.as_signed < rhs.as_signed) {
        return NumberOrder::less;
      }
      if (lhs.as_signed > rhs.as_signed) {
        return NumberOrder::greater;
      }
      return NumberOrder::equal;
    }
    if (lhs.is_unsigned && rhs.is_unsigned) {
      if (lhs.as_unsigned < rhs.as_unsigned) {
        return NumberOrder::less;
      }
      if (lhs.as_unsigned > rhs.as_unsigned) {
        return NumberOrder::greater;
      }
      return NumberOrder::equal;
    }
    if (lhs.is_unsigned) {
      // Mixed sign: a negative signed value is always smaller; otherwise cast
      // it to unsigned after the sign check, never before.
      if (rhs.as_signed < 0) {
        return NumberOrder::greater;
      }
      const std::uint64_t signed_value = static_cast<std::uint64_t>(rhs.as_signed);
      if (lhs.as_unsigned < signed_value) {
        return NumberOrder::less;
      }
      if (lhs.as_unsigned > signed_value) {
        return NumberOrder::greater;
      }
      return NumberOrder::equal;
    }
    return reverse(compare_numbers(rhs, lhs));
  }

  if (lhs.is_integer) {
    return lhs.is_unsigned ? compare_unsigned_real(lhs.as_unsigned, rhs.as_real)
                           : compare_signed_real(lhs.as_signed, rhs.as_real);
  }
  if (rhs.is_integer) {
    return reverse(rhs.is_unsigned ? compare_unsigned_real(rhs.as_unsigned, lhs.as_real)
                                   : compare_signed_real(rhs.as_signed, lhs.as_real));
  }
  if (std::isnan(lhs.as_real) || std::isnan(rhs.as_real)) {
    return NumberOrder::unordered;
  }
  if (lhs.as_real < rhs.as_real) {
    return NumberOrder::less;
  }
  if (lhs.as_real > rhs.as_real) {
    return NumberOrder::greater;
  }
  return NumberOrder::equal;
}

// Bit-copy helpers avoid strict-aliasing and alignment issues of a reinterpret_cast.
double decode_double(std::uint64_t bits) noexcept {
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

std::uint64_t encode_double(double value) noexcept {
  std::uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  return bits;
}

std::int64_t decode_signed(std::uint64_t bits) noexcept {
  std::int64_t value = 0;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

}  // namespace detail

std::size_t ParsedDocument::node_count() const noexcept { return nodes_.size(); }

bool ParsedDocument::empty() const noexcept { return nodes_.empty(); }

bool ValueView::valid() const noexcept { return doc_ != nullptr && index_ < doc_->nodes_.size(); }

bool ValueView::as_boolean() const noexcept {
  return valid() && node().type == ValueType::boolean && node().scalar != 0;
}

std::int64_t ValueView::as_integer() const noexcept { return as_number().as_signed; }

double ValueView::as_double() const noexcept { return as_number().as_real; }

std::string_view ValueView::as_string() const noexcept {
  if (!valid()) {
    return {};
  }
  const detail::Node& current = node();
  if (current.type != ValueType::string) {
    return {};
  }
  return std::string_view(doc_->chars_.data() + current.text_off, current.text_len);
}

std::string_view ValueView::key() const noexcept {
  if (!valid()) {
    return {};
  }
  const detail::Node& current = node();
  if (current.key_len == 0) {
    return {};
  }
  return std::string_view(doc_->chars_.data() + current.key_off, current.key_len);
}

std::size_t ValueView::size() const noexcept {
  if (!valid()) {
    return 0;
  }
  const detail::Node& current = node();
  if (current.type != ValueType::array && current.type != ValueType::object) {
    return 0;
  }
  return current.child_count;
}

bool ValueView::empty() const noexcept { return size() == 0; }

ValueView ValueView::at(std::size_t position) const noexcept {
  if (!valid()) {
    return {};
  }
  const detail::Node& current = node();
  if (current.type != ValueType::array || position >= current.child_count) {
    return {};
  }
  return child_at(position);
}

ValueView ValueView::find(std::string_view key_name) const noexcept {
  if (!valid()) {
    return {};
  }
  const detail::Node& current = node();
  if (current.type != ValueType::object) {
    return {};
  }
  // Large objects carry a sorted child-id index built in DocumentBuilder::finish(),
  // so the lookup is a lower_bound over that slice instead of a linear scan. The
  // index is stable-sorted by key, so duplicates still resolve to the first
  // occurrence in document order, exactly like the scan below.
  if ((current.flags & detail::node_flag_indexed) != 0) {
    const std::uint32_t base = current.index_off;
    std::uint32_t low = 0;
    std::uint32_t high = current.child_count;
    while (low < high) {
      const std::uint32_t mid = low + (high - low) / 2;
      const std::uint32_t child = doc_->member_index_[static_cast<std::size_t>(base) + mid];
      const detail::Node& candidate = doc_->nodes_[child];
      const std::string_view stored(doc_->chars_.data() + candidate.key_off, candidate.key_len);
      if (stored < key_name) {
        low = mid + 1;
      } else {
        high = mid;
      }
    }
    if (low < current.child_count) {
      const std::uint32_t child = doc_->member_index_[static_cast<std::size_t>(base) + low];
      const detail::Node& candidate = doc_->nodes_[child];
      const std::string_view stored(doc_->chars_.data() + candidate.key_off, candidate.key_len);
      if (stored == key_name) {
        return ValueView(doc_, child);
      }
    }
    return {};
  }
  // Linear scan for small objects: the arena has no per-object key table at this
  // size, and the children array is one cache line away. Keys are stored on child
  // nodes, so the comparison reads directly from the shared text buffer.
  for (std::uint32_t index = 0; index < current.child_count; ++index) {
    const std::uint32_t child = doc_->children_[static_cast<std::size_t>(current.child_off) + index];
    const detail::Node& candidate = doc_->nodes_[child];
    const std::string_view stored(doc_->chars_.data() + candidate.key_off, candidate.key_len);
    if (stored == key_name) {
      return ValueView(doc_, child);
    }
  }
  return {};
}

bool ValueView::contains(std::string_view key_name) const noexcept { return find(key_name).valid(); }

ValueView::Iterator ValueView::begin() const noexcept {
  if (!is_container()) {
    return Iterator();
  }
  return Iterator(*this, 0);
}

ValueView::Iterator ValueView::end() const noexcept {
  if (!is_container()) {
    return Iterator();
  }
  return Iterator(*this, size());
}

bool operator==(const ValueView& lhs, const ValueView& rhs) noexcept {
  return lhs.doc_ == rhs.doc_ && lhs.index_ == rhs.index_;
}

bool operator!=(const ValueView& lhs, const ValueView& rhs) noexcept { return !(lhs == rhs); }

const detail::Node& ValueView::node() const noexcept { return doc_->nodes_[index_]; }

ValueView ValueView::child_at(std::size_t position) const noexcept {
  const detail::Node& current = node();
  return ValueView(doc_, doc_->children_[static_cast<std::size_t>(current.child_off) + position]);
}

// The only place that decodes the scalar word. A non-numeric view yields a
// default-constructed NumberView (is_integer == false, as_real == 0.0), so
// callers must gate on is_number() first; every caller in the library does.
NumberView ValueView::as_number() const noexcept {
  NumberView out;
  if (!valid()) {
    return out;
  }
  const detail::Node& current = node();
  switch (current.type) {
    case ValueType::integer: {
      out.is_integer = true;
      out.is_unsigned = (current.flags & detail::node_flag_unsigned) != 0;
      out.as_unsigned = current.scalar;
      // as_signed is intentionally 0 rather than a truncated value when the
      // integer does not fit; callers must check is_unsigned first.
      const bool fits_signed = current.scalar <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
      out.as_signed = out.is_unsigned ? (fits_signed ? static_cast<std::int64_t>(current.scalar) : 0)
                                      : detail::decode_signed(current.scalar);
      out.as_real = out.is_unsigned ? static_cast<double>(current.scalar) : static_cast<double>(out.as_signed);
      break;
    }
    case ValueType::real:
      out.is_integer = false;
      out.is_unsigned = false;
      out.as_real = detail::decode_double(current.scalar);
      break;
    default:
      break;
  }
  return out;
}

// Node 0 is the root by convention rather than by enforcement: a child can only
// be attached to an existing parent, so the first node allocated is necessarily
// some root, and every adapter builds the document root first.
ValueView ParsedDocument::root() const noexcept {
  if (nodes_.empty()) {
    return ValueView();
  }
  return ValueView(this, 0);
}

bool deep_equal(const ValueView& lhs, const ValueView& rhs) noexcept {
  // Explicit stack avoids call-stack overflow on deeply nested JSON values
  // (e.g., 20,000+ levels in const/enum/uniqueItems) while staying
  // allocation-free for typical nesting depths <= 64.
  detail::SmallVector<std::pair<ValueView, ValueView>, 64> stack;
  stack.push_back(std::make_pair(lhs, rhs));
  while (!stack.empty()) {
    const std::pair<ValueView, ValueView> pair = stack.back();
    stack.pop_back();
    const ValueView& a = pair.first;
    const ValueView& b = pair.second;

    const bool a_valid = a.valid();
    const bool b_valid = b.valid();
    if (!a_valid || !b_valid) {
      if (a_valid != b_valid) {
        return false;
      }
      continue;
    }

    const ValueType a_type = a.type();
    const ValueType b_type = b.type();
    const bool a_number = a_type == ValueType::integer || a_type == ValueType::real;
    const bool b_number = b_type == ValueType::integer || b_type == ValueType::real;

    // JSON numbers compare by value across types, so 1 and 1.0 are equal.
    // compare_numbers keeps integer-integer comparisons exact.
    if (a_number || b_number) {
      if (!(a_number && b_number)) {
        return false;
      }
      if (detail::compare_numbers(a.as_number(), b.as_number()) != detail::NumberOrder::equal) {
        return false;
      }
      continue;
    }

    if (a_type != b_type) {
      return false;
    }
    switch (a_type) {
      case ValueType::null_value:
        break;
      case ValueType::boolean:
        if (a.as_boolean() != b.as_boolean()) {
          return false;
        }
        break;
      case ValueType::string:
        if (a.as_string() != b.as_string()) {
          return false;
        }
        break;
      case ValueType::array:
        if (a.size() != b.size()) {
          return false;
        }
        for (std::size_t index = 0; index < a.size(); ++index) {
          stack.push_back(std::make_pair(a.at(index), b.at(index)));
        }
        break;
      case ValueType::object:
        if (a.size() != b.size()) {
          return false;
        }
        // Match by name, not position: member order is not significant in JSON.
        // Duplicate member names are matched by occurrence rank so equality stays
        // symmetric and distinguishes `{x:1,x:1}` from `{x:1,y:999}`.
        for (const ValueView member : a) {
          const std::string_view key = member.key();
          const ValueView first_in_a = a.find(key);
          ValueView other;
          if (first_in_a.valid() && first_in_a.index() == member.index()) {
            other = b.find(key);
          } else {
            std::size_t occurrence = 0;
            for (const ValueView earlier : a) {
              if (earlier.index() == member.index()) {
                break;
              }
              if (earlier.key() == key) {
                ++occurrence;
              }
            }
            std::size_t seen = 0;
            for (const ValueView candidate : b) {
              if (candidate.key() == key) {
                if (seen == occurrence) {
                  other = candidate;
                  break;
                }
                ++seen;
              }
            }
          }
          if (!other.valid()) {
            return false;
          }
          stack.push_back(std::make_pair(member, other));
        }
        break;
      default:
        return false;
    }
  }
  return true;
}

}  // namespace oascpp
