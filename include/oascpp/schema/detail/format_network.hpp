#pragma once

// Hostname, email, IPv4/IPv6, UUID, and URI validators for JSON Schema formats.

#include <cstddef>
#include <oascpp/schema/detail/format_chars.hpp>
#include <string_view>

namespace oascpp::schema::detail {

[[nodiscard]] inline bool is_valid_hostname(std::string_view value) {
  if (value.empty() || value.size() > 253) {
    return false;
  }
  // A single trailing dot is legal.
  if (value.back() == '.') {
    value.remove_suffix(1);
  }
  if (value.empty()) {
    return false;
  }
  std::size_t start = 0;
  while (true) {
    const std::size_t dot = value.find('.', start);
    const std::string_view label =
        value.substr(start, dot == std::string_view::npos ? value.size() - start : dot - start);
    if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-') {
      return false;
    }
    for (const char character : label) {
      if (!is_alpha(character) && !is_digit(character) && character != '-') {
        return false;
      }
    }
    if (dot == std::string_view::npos) {
      return true;
    }
    start = dot + 1;
  }
}

[[nodiscard]] inline bool is_valid_ipv4(std::string_view value) {
  std::size_t position = 0;
  for (int part = 0; part < 4; ++part) {
    const std::size_t start = position;
    while (position < value.size() && is_digit(value[position])) {
      ++position;
    }
    const std::size_t length = position - start;
    if (length == 0 || length > 3) {
      return false;
    }
    if (length > 1 && value[start] == '0') {
      return false;
    }
    unsigned octet = 0;
    for (std::size_t index = start; index < position; ++index) {
      octet = octet * 10 + static_cast<unsigned>(value[index] - '0');
    }
    if (octet > 255) {
      return false;
    }
    if (part < 3) {
      if (position >= value.size() || value[position] != '.') {
        return false;
      }
      ++position;
    }
  }
  return position == value.size();
}

// Parses a colon separated group run. When `allow_ipv4_tail` is set, a dotted
// quad may terminate the run and counts as two groups.
[[nodiscard]] inline bool parse_ipv6_groups(std::string_view value, bool allow_ipv4_tail, std::size_t& count) {
  count = 0;
  if (value.empty()) {
    return true;
  }
  std::size_t position = 0;
  while (true) {
    const std::size_t colon = value.find(':', position);
    const std::string_view group =
        value.substr(position, colon == std::string_view::npos ? value.size() - position : colon - position);
    if (group.empty()) {
      return false;
    }
    if (group.find('.') != std::string_view::npos) {
      if (!allow_ipv4_tail || colon != std::string_view::npos || !is_valid_ipv4(group)) {
        return false;
      }
      count += 2;
      return true;
    }
    if (group.size() > 4) {
      return false;
    }
    for (const char character : group) {
      if (!is_hex(character)) {
        return false;
      }
    }
    ++count;
    if (colon == std::string_view::npos) {
      return true;
    }
    position = colon + 1;
  }
}

[[nodiscard]] inline bool is_valid_ipv6(std::string_view value) {
  if (value.empty()) {
    return false;
  }
  const std::size_t compression = value.find("::");
  if (compression == std::string_view::npos) {
    std::size_t count = 0;
    return parse_ipv6_groups(value, true, count) && count == 8;
  }
  if (value.find("::", compression + 1) != std::string_view::npos) {
    return false;
  }
  const std::string_view left = value.substr(0, compression);
  const std::string_view right = value.substr(compression + 2);
  std::size_t left_count = 0;
  std::size_t right_count = 0;
  if (!parse_ipv6_groups(left, right.empty(), left_count) || !parse_ipv6_groups(right, true, right_count)) {
    return false;
  }
  // "::" must stand for at least one elided group.
  return left_count + right_count < 8;
}

// RFC 5322 dot-atom, or a quoted string with backslash escapes.
[[nodiscard]] inline bool valid_email_local(std::string_view local) {
  if (local.empty() || local.size() > 64) {
    return false;
  }
  if (local.front() == '"') {
    if (local.size() < 2 || local.back() != '"') {
      return false;
    }
    const std::size_t end = local.size() - 1;
    std::size_t index = 1;
    while (index < end) {
      const char character = local[index];
      if (character == '\\') {
        ++index;
        if (index >= end) {
          return false;
        }
        const unsigned char escaped = static_cast<unsigned char>(local[index]);
        if (escaped <= 0x1F || escaped >= 0x7F) {
          return false;
        }
        ++index;
        continue;
      }
      if (character == '"') {
        return false;
      }
      const unsigned char byte = static_cast<unsigned char>(character);
      if (byte <= 0x1F || byte >= 0x7F) {
        return false;
      }
      ++index;
    }
    return true;
  }

  if (local.front() == '.' || local.back() == '.' || local.find("..") != std::string_view::npos) {
    return false;
  }
  for (const char character : local) {
    const bool atext = is_alpha(character) || is_digit(character) || character == '!' || character == '#' ||
                       character == '$' || character == '%' || character == '&' || character == '\'' ||
                       character == '*' || character == '+' || character == '-' || character == '/' ||
                       character == '=' || character == '?' || character == '^' || character == '_' ||
                       character == '`' || character == '{' || character == '|' || character == '}' ||
                       character == '~' || character == '.';
    if (!atext) {
      return false;
    }
  }
  return true;
}

// A host name, or an address literal in square brackets. Unlike a bare hostname,
// an email domain may not end with a dot.
[[nodiscard]] inline bool valid_email_domain(std::string_view domain) {
  if (domain.empty()) {
    return false;
  }
  if (domain.front() == '[') {
    if (domain.size() < 3 || domain.back() != ']') {
      return false;
    }
    const std::string_view inner = domain.substr(1, domain.size() - 2);
    if (inner.size() > 5) {
      std::string_view tag = inner.substr(0, 5);
      char lowered[6] = {};
      for (std::size_t index = 0; index < 5; ++index) {
        const char character = tag[index];
        lowered[index] = (character >= 'A' && character <= 'Z') ? static_cast<char>(character - 'A' + 'a') : character;
      }
      tag = std::string_view(lowered, 5);
      if (tag == "ipv6:") {
        return is_valid_ipv6(inner.substr(5));
      }
    }
    return is_valid_ipv4(inner);
  }
  if (domain.back() == '.') {
    return false;
  }
  return is_valid_hostname(domain);
}

[[nodiscard]] inline bool is_valid_email(std::string_view value) {
  if (value.size() > 254) {
    return false;
  }
  const std::size_t at = value.rfind('@');
  if (at == std::string_view::npos || at == 0 || at + 1 >= value.size()) {
    return false;
  }
  const std::string_view local = value.substr(0, at);
  // A quoted local part may contain '@', so only unquoted forms must have a
  // single separator.
  if (local.front() != '"' && value.find('@') != at) {
    return false;
  }
  return valid_email_local(local) && valid_email_domain(value.substr(at + 1));
}

[[nodiscard]] inline bool is_valid_uuid(std::string_view value) {
  if (value.size() != 36) {
    return false;
  }
  for (std::size_t index = 0; index < value.size(); ++index) {
    if (index == 8 || index == 13 || index == 18 || index == 23) {
      if (value[index] != '-') {
        return false;
      }
    } else if (!is_hex(value[index])) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] inline bool is_valid_uri_reference(std::string_view value, bool require_scheme = false) {
  for (const char character : value) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (byte <= 0x20 || byte >= 0x7F) {
      return false;
    }
    if (character == '<' || character == '>' || character == '"' || character == '{' || character == '}' ||
        character == '|' || character == '\\' || character == '^' || character == '`') {
      return false;
    }
  }
  for (std::size_t index = 0; index < value.size(); ++index) {
    if (value[index] == '%') {
      if (index + 2 >= value.size() || !is_hex(value[index + 1]) || !is_hex(value[index + 2])) {
        return false;
      }
      index += 2;
    }
  }
  if (!require_scheme) {
    return true;
  }
  if (value.empty() || !is_alpha(value.front())) {
    return false;
  }
  for (std::size_t index = 1; index < value.size(); ++index) {
    const char character = value[index];
    if (character == ':') {
      return true;
    }
    if (!is_alpha(character) && !is_digit(character) && character != '+' && character != '-' && character != '.') {
      return false;
    }
  }
  return false;
}

[[nodiscard]] inline bool is_valid_uri(std::string_view value) { return is_valid_uri_reference(value, true); }

}  // namespace oascpp::schema::detail
