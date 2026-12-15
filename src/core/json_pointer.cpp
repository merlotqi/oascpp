/**
 * @file json_pointer.cpp
 * @brief RFC 6901 reference-token escaping and unescaping.
 *
 * Both directions are single-pass and allocation-free apart from the result
 * string. Escaping cannot be expressed as two chained replace() calls: replacing
 * '~' first and '/' second would re-escape the '~' introduced by "~1" into
 * "~01". Unescaping deliberately passes unknown escapes through instead of
 * failing, because callers use it while rendering diagnostics and must not
 * abort on a malformed pointer they are only trying to describe.
 */

#include <oascpp/json_pointer.hpp>

#include <cstddef>

#include "../detail/json_pointer_nav.hpp"

namespace oascpp {
namespace {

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

void append_escaped_pointer_token(std::string& out, std::string_view token) {
  // '~' must be escaped before '/', otherwise the '~' introduced by "~1"
  // would be escaped again into "~01". Per-character scanning avoids that.
  for (const char character : token) {
    if (character == '~') {
      out.append("~0");
    } else if (character == '/') {
      out.append("~1");
    } else {
      out.push_back(character);
    }
  }
}

std::string escape_pointer_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  append_escaped_pointer_token(out, token);
  return out;
}

std::string unescape_pointer_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  std::size_t index = 0;
  while (index < token.size()) {
    // Unknown escapes are copied through rather than rejected; the spec leaves
    // them undefined, and callers of this helper never report an error.
    if (token[index] == '~' && index + 1 < token.size()) {
      const char next = token[index + 1];
      if (next == '0') {
        out.push_back('~');
        index += 2;
        continue;
      }
      if (next == '1') {
        out.push_back('/');
        index += 2;
        continue;
      }
    }
    out.push_back(token[index]);
    ++index;
  }
  return out;
}

Result<JsonPointer> parse_json_pointer(std::string_view pointer) {
  JsonPointer parsed;
  if (pointer.empty()) {
    return parsed;
  }
  if (pointer.front() != '/') {
    return Error{CoreError::parse_error, "JSON Pointer must be empty or begin with '/'"};
  }

  std::size_t position = 0;
  while (position < pointer.size()) {
    const std::size_t start = position + 1;
    std::size_t end = pointer.find('/', start);
    if (end == std::string_view::npos) {
      end = pointer.size();
    }
    std::string token;
    if (!decode_reference_token(pointer.substr(start, end - start), token)) {
      return Error{CoreError::parse_error, "JSON Pointer contains an invalid '~' escape"};
    }
    parsed.tokens_.push_back(std::move(token));
    position = end;
  }
  return parsed;
}

ValueView resolve_json_pointer(ValueView root, const JsonPointer& pointer) noexcept {
  ValueView target = root;
  for (const std::string& token : pointer.tokens()) {
    target = oascpp::detail::descend_pointer(target, token);
    if (!target.valid()) {
      return ValueView();
    }
  }
  return target;
}

}  // namespace oascpp
