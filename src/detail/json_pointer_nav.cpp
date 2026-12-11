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
    if (token.empty() || (token.size() > 1 && token[0] == '0')) {
      return ValueView();
    }
    std::size_t index = 0;
    for (const char ch : token) {
      if (ch < '0' || ch > '9') {
        return ValueView();
      }
      const std::size_t digit = static_cast<std::size_t>(ch - '0');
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
