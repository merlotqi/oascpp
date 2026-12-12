/**
 * @file json_pointer_nav.cpp
 * @brief RFC 6901 descent over a parsed arena, shared by both compilers.
 *
 * descend_pointer() enforces the canonical array-index form (no empty token, no
 * leading zeros) and checks for overflow *before* multiplying, so a long digit
 * string cannot wrap around onto a live element. resolve_pointer_fragment()
 * percent-decodes each token before unescaping it, because '%2F' is a literal
 * '/' inside a token rather than a separator.
 */

#include "json_pointer_nav.hpp"

#include <cstddef>
#include <limits>
#include <oascpp/json_pointer.hpp>
#include <string>

#include "uri.hpp"

namespace oascpp::detail {

ValueView descend_pointer(ValueView container, std::string_view token) noexcept {
  if (container.is_object()) {
    return container.find(token);
  }
  if (container.is_array()) {
    // RFC 6901 array indices are canonical: no empty token and no leading zero.
    if (token.empty() || (token.size() > 1 && token[0] == '0')) {
      return ValueView();
    }
    std::size_t index = 0;
    for (const char ch : token) {
      if (ch < '0' || ch > '9') {
        return ValueView();
      }
      const std::size_t digit = static_cast<std::size_t>(ch - '0');
      // Check before multiplying so a very long index cannot wrap around and
      // accidentally land on an existing element.
      if (index > (std::numeric_limits<std::size_t>::max() - digit) / 10) {
        return ValueView();
      }
      index = index * 10 + digit;
    }
    return container.at(index);
  }
  return ValueView();
}

ValueView resolve_pointer_fragment(ValueView root, std::string_view fragment) {
  if (fragment.empty()) {
    return root;
  }
  if (fragment.front() != '/') {
    return ValueView();
  }
  ValueView target = root;
  std::size_t position = 0;
  while (position < fragment.size()) {
    const std::size_t start = position + 1;
    std::size_t end = fragment.find('/', start);
    if (end == std::string_view::npos) {
      end = fragment.size();
    }
    // Percent-decoding comes first: '%2F' is a literal '/' inside a token, and
    // must not be split into a pointer separator before it is decoded.
    const std::string token = unescape_pointer_token(percent_decode(fragment.substr(start, end - start)));
    target = descend_pointer(target, token);
    if (!target.valid()) {
      return ValueView();
    }
    position = end;
  }
  return target;
}

}  // namespace oascpp::detail
