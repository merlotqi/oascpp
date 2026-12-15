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
namespace {

[[nodiscard]] bool has_valid_percent_escapes(std::string_view value) noexcept {
  for (std::size_t index = 0; index < value.size(); ++index) {
    if (value[index] != '%') {
      continue;
    }
    if (index + 2 >= value.size()) {
      return false;
    }
    const auto is_hex = [](char character) {
      return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f') ||
             (character >= 'A' && character <= 'F');
    };
    if (!is_hex(value[index + 1]) || !is_hex(value[index + 2])) {
      return false;
    }
    index += 2;
  }
  return true;
}

[[nodiscard]] bool decode_reference_token(std::string_view token, std::string& decoded) {
  decoded.clear();
  decoded.reserve(token.size());
  for (std::size_t index = 0; index < token.size(); ++index) {
    if (token[index] != '~') {
      decoded.push_back(token[index]);
      continue;
    }
    if (index + 1 >= token.size()) {
      return false;
    }
    if (token[index + 1] == '0') {
      decoded.push_back('~');
    } else if (token[index + 1] == '1') {
      decoded.push_back('/');
    } else {
      return false;
    }
    ++index;
  }
  return true;
}

}  // namespace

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
    const std::string_view encoded = fragment.substr(start, end - start);
    if (!has_valid_percent_escapes(encoded)) {
      return ValueView();
    }
    // Percent-decoding comes first: '%2F' is a literal '/' inside a token, and
    // must not be split into a pointer separator before it is decoded.
    std::string token;
    if (!decode_reference_token(percent_decode(encoded), token)) {
      return ValueView();
    }
    target = descend_pointer(target, token);
    if (!target.valid()) {
      return ValueView();
    }
    position = end;
  }
  return target;
}

}  // namespace oascpp::detail
