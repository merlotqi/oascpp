#pragma once

// Opt-in FormatChecker implementing the standard JSON Schema formats in plain
// C++17. Zero dependencies, no <regex>: the `regex` format takes a pluggable
// predicate so callers can supply std::regex, RE2, or nothing at all.
//
// Unknown formats return true, which is what the specification requires: an
// implementation must not fail a format it does not understand.

#include <cstddef>
#include <functional>
#include <oascpp/schema/validator.hpp>
#include <string_view>
#include <utility>

namespace oascpp::schema {
namespace format_detail {

[[nodiscard]] constexpr bool is_digit(char character) noexcept {
  return character >= '0' && character <= '9';
}

[[nodiscard]] constexpr bool is_hex(char character) noexcept {
  return is_digit(character) || (character >= 'a' && character <= 'f') || (character >= 'A' && character <= 'F');
}

[[nodiscard]] constexpr bool is_alpha(char character) noexcept {
  return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

// Reads exactly `count` digits starting at `offset`. Sets `ok` to false when a
// non-digit is found; callers have already validated the length.
[[nodiscard]] inline unsigned read_digits(std::string_view value, std::size_t offset, std::size_t count,
                                          bool& ok) noexcept {
  unsigned result = 0;
  for (std::size_t index = 0; index < count; ++index) {
    const char character = value[offset + index];
    if (!is_digit(character)) {
      ok = false;
      return 0;
    }
    result = result * 10 + static_cast<unsigned>(character - '0');
  }
  return result;
}

[[nodiscard]] inline bool valid_date(std::string_view value) {
  if (value.size() != 10 || value[4] != '-' || value[7] != '-') {
    return false;
  }
  bool ok = true;
  const unsigned year = read_digits(value, 0, 4, ok);
  const unsigned month = read_digits(value, 5, 2, ok);
  const unsigned day = read_digits(value, 8, 2, ok);
  if (!ok || month < 1 || month > 12) {
    return false;
  }
  static constexpr unsigned kDaysInMonth[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  unsigned limit = kDaysInMonth[month - 1];
  const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
  if (month == 2 && leap) {
    limit = 29;
  }
  return day >= 1 && day <= limit;
}

[[nodiscard]] inline bool valid_time(std::string_view value) {
  // HH:MM:SS[.frac](Z | ±HH:MM)
  if (value.size() < 9 || value[2] != ':' || value[5] != ':') {
    return false;
  }
  bool ok = true;
  const unsigned hour = read_digits(value, 0, 2, ok);
  const unsigned minute = read_digits(value, 3, 2, ok);
  const unsigned second = read_digits(value, 6, 2, ok);
  if (!ok || hour > 23 || minute > 59 || second > 60) {
    return false;
  }

  std::size_t position = 8;
  if (position < value.size() && value[position] == '.') {
    ++position;
    const std::size_t start = position;
    while (position < value.size() && is_digit(value[position])) {
      ++position;
    }
    if (position == start) {
      return false;
    }
  }
  if (position >= value.size()) {
    return false;
  }
  if (value[position] == 'Z' || value[position] == 'z') {
    return position + 1 == value.size();
  }
  if (value[position] != '+' && value[position] != '-') {
    return false;
  }
  if (position + 6 != value.size() || value[position + 3] != ':') {
    return false;
  }
  bool zone_ok = true;
  const unsigned zone_hour = read_digits(value, position + 1, 2, zone_ok);
  const unsigned zone_minute = read_digits(value, position + 4, 2, zone_ok);
  return zone_ok && zone_hour <= 23 && zone_minute <= 59;
}

[[nodiscard]] inline bool valid_date_time(std::string_view value) {
  if (value.size() < 11 || (value[10] != 'T' && value[10] != 't')) {
    return false;
  }
  return valid_date(value.substr(0, 10)) && valid_time(value.substr(11));
}

[[nodiscard]] inline bool valid_duration(std::string_view value) {
  if (value.size() < 2 || value[0] != 'P') {
    return false;
  }
  std::size_t position = 1;
  bool any_unit = false;

  // Date part, terminated by 'T' or the end of the string.
  while (position < value.size() && value[position] != 'T') {
    const std::size_t start = position;
    while (position < value.size() && is_digit(value[position])) {
      ++position;
    }
    if (position == start || position >= value.size()) {
      return false;
    }
    const char unit = value[position];
    if (unit != 'Y' && unit != 'M' && unit != 'D' && unit != 'W') {
      return false;
    }
    ++position;
    any_unit = true;
  }

  if (position < value.size()) {
    ++position;  // consume 'T'
    bool time_unit = false;
    while (position < value.size()) {
      const std::size_t start = position;
      while (position < value.size() && is_digit(value[position])) {
        ++position;
      }
      if (position == start || position >= value.size()) {
        return false;
      }
      const char unit = value[position];
      if (unit != 'H' && unit != 'M' && unit != 'S') {
        return false;
      }
      ++position;
      time_unit = true;
    }
    if (!time_unit) {
      return false;
    }
  }
  return any_unit;
}

[[nodiscard]] inline bool valid_hostname(std::string_view value) {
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
    const std::string_view label = value.substr(start, dot == std::string_view::npos ? value.size() - start : dot - start);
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

[[nodiscard]] inline bool valid_email(std::string_view value) {
  if (value.size() > 254) {
    return false;
  }
  const std::size_t at = value.rfind('@');
  if (at == std::string_view::npos || at == 0 || at + 1 >= value.size() || value.find('@') != at) {
    return false;
  }
  const std::string_view local = value.substr(0, at);
  if (local.size() > 64 || local.front() == '.' || local.back() == '.') {
    return false;
  }
  if (local.find("..") != std::string_view::npos) {
    return false;
  }
  for (const char character : local) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (byte <= 0x20 || byte == 0x7F) {
      return false;
    }
  }
  return valid_hostname(value.substr(at + 1));
}

[[nodiscard]] inline bool valid_ipv4(std::string_view value) {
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
      if (!allow_ipv4_tail || colon != std::string_view::npos || !valid_ipv4(group)) {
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

[[nodiscard]] inline bool valid_ipv6(std::string_view value) {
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

[[nodiscard]] inline bool valid_uuid(std::string_view value) {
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

[[nodiscard]] inline bool valid_uri_reference(std::string_view value, bool require_scheme) {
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

[[nodiscard]] inline bool valid_json_pointer(std::string_view value) {
  if (value.empty()) {
    return true;
  }
  if (value.front() != '/') {
    return false;
  }
  for (std::size_t index = 1; index < value.size(); ++index) {
    if (value[index] == '~') {
      if (index + 1 >= value.size() || (value[index + 1] != '0' && value[index + 1] != '1')) {
        return false;
      }
      ++index;
    }
  }
  return true;
}

[[nodiscard]] inline bool valid_relative_json_pointer(std::string_view value) {
  if (value.empty()) {
    return false;
  }
  std::size_t position = 0;
  if (value.front() == '0') {
    position = 1;
  } else if (value.front() >= '1' && value.front() <= '9') {
    position = 1;
    while (position < value.size() && is_digit(value[position])) {
      ++position;
    }
  } else {
    return false;
  }
  if (position == value.size()) {
    return true;
  }
  if (value[position] == '#') {
    return position + 1 == value.size();
  }
  if (value[position] != '/') {
    return false;
  }
  return valid_json_pointer(value.substr(position));
}

}  // namespace format_detail

// `regex_validator` decides the `regex` format; pass is_valid_std_regex() from
// std_regex.hpp when std::regex is acceptable, or leave it empty to accept all.
[[nodiscard]] inline FormatChecker make_default_format_checker(
    std::function<bool(std::string_view)> regex_validator = {}) {
  return [regex_validator = std::move(regex_validator)](std::string_view format, std::string_view value) {
    if (format == "date") {
      return format_detail::valid_date(value);
    }
    if (format == "time") {
      return format_detail::valid_time(value);
    }
    if (format == "date-time") {
      return format_detail::valid_date_time(value);
    }
    if (format == "duration") {
      return format_detail::valid_duration(value);
    }
    if (format == "email" || format == "idn-email") {
      return format_detail::valid_email(value);
    }
    if (format == "hostname" || format == "idn-hostname") {
      return format_detail::valid_hostname(value);
    }
    if (format == "ipv4") {
      return format_detail::valid_ipv4(value);
    }
    if (format == "ipv6") {
      return format_detail::valid_ipv6(value);
    }
    if (format == "uuid") {
      return format_detail::valid_uuid(value);
    }
    if (format == "uri") {
      return format_detail::valid_uri_reference(value, true);
    }
    if (format == "uri-reference" || format == "iri" || format == "iri-reference") {
      return format_detail::valid_uri_reference(value, format == "iri");
    }
    if (format == "json-pointer") {
      return format_detail::valid_json_pointer(value);
    }
    if (format == "relative-json-pointer") {
      return format_detail::valid_relative_json_pointer(value);
    }
    if (format == "regex") {
      return regex_validator ? regex_validator(value) : true;
    }
    return true;
  };
}

}  // namespace oascpp::schema
