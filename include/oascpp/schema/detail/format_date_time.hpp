#pragma once

// RFC 3339 date/time and ISO 8601 duration validators for JSON Schema formats.

#include <cstddef>
#include <oascpp/schema/detail/format_chars.hpp>
#include <string_view>

namespace oascpp::schema::detail {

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

[[nodiscard]] inline bool is_valid_date(std::string_view value) {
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

[[nodiscard]] inline bool is_valid_time(std::string_view value) {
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

  int offset_minutes = 0;
  if (value[position] == 'Z' || value[position] == 'z') {
    if (position + 1 != value.size()) {
      return false;
    }
  } else {
    if (value[position] != '+' && value[position] != '-') {
      return false;
    }
    if (position + 6 != value.size() || value[position + 3] != ':') {
      return false;
    }
    bool zone_ok = true;
    const unsigned zone_hour = read_digits(value, position + 1, 2, zone_ok);
    const unsigned zone_minute = read_digits(value, position + 4, 2, zone_ok);
    if (!zone_ok || zone_hour > 23 || zone_minute > 59) {
      return false;
    }
    offset_minutes = static_cast<int>(zone_hour) * 60 + static_cast<int>(zone_minute);
    if (value[position] == '-') {
      offset_minutes = -offset_minutes;
    }
  }

  if (second == 60) {
    // Leap seconds only exist at 23:59:60 UTC.
    int utc = static_cast<int>(hour) * 60 + static_cast<int>(minute) - offset_minutes;
    utc = ((utc % 1440) + 1440) % 1440;
    return utc == 23 * 60 + 59;
  }
  return true;
}

[[nodiscard]] inline bool is_valid_date_time(std::string_view value) {
  if (value.size() < 11 || (value[10] != 'T' && value[10] != 't')) {
    return false;
  }
  return is_valid_date(value.substr(0, 10)) && is_valid_time(value.substr(11));
}

[[nodiscard]] inline bool is_valid_duration(std::string_view value) {
  if (value.size() < 2 || value[0] != 'P') {
    return false;
  }

  std::size_t position = 1;
  bool has_year = false;
  bool has_month = false;
  bool has_week = false;
  bool has_day = false;
  bool has_hour = false;
  bool has_minute = false;
  bool has_second = false;

  // Date part: Y, M, W, D in that order, each at most once.
  while (position < value.size() && value[position] != 'T') {
    const std::size_t start = position;
    while (position < value.size() && is_digit(value[position])) {
      ++position;
    }
    if (position == start || position >= value.size()) {
      return false;
    }
    const char unit = value[position];
    ++position;
    switch (unit) {
      case 'Y':
        if (has_year || has_month || has_week || has_day) {
          return false;
        }
        has_year = true;
        break;
      case 'M':
        if (has_month || has_week || has_day) {
          return false;
        }
        has_month = true;
        break;
      case 'W':
        if (has_year || has_month || has_week || has_day) {
          return false;
        }
        has_week = true;
        break;
      case 'D':
        if (has_week || has_day) {
          return false;
        }
        has_day = true;
        break;
      default:
        return false;
    }
  }

  bool saw_time_separator = false;
  if (position < value.size()) {
    saw_time_separator = true;
    ++position;  // consume 'T'
    while (position < value.size()) {
      const std::size_t start = position;
      while (position < value.size() && is_digit(value[position])) {
        ++position;
      }
      if (position == start || position >= value.size()) {
        return false;
      }
      const char unit = value[position];
      ++position;
      switch (unit) {
        case 'H':
          if (has_hour || has_minute || has_second) {
            return false;
          }
          has_hour = true;
          break;
        case 'M':
          if (has_minute || has_second) {
            return false;
          }
          has_minute = true;
          break;
        case 'S':
          if (has_second) {
            return false;
          }
          has_second = true;
          break;
        default:
          return false;
      }
    }
  }

  const bool has_date = has_year || has_month || has_week || has_day;
  const bool has_time = has_hour || has_minute || has_second;
  if (!has_date && !has_time) {
    return false;
  }
  if (saw_time_separator && !has_time) {
    return false;
  }
  // Weeks are a standalone unit.
  if (has_week && (has_year || has_month || has_day || has_time)) {
    return false;
  }
  // A middle component may not be skipped between two present ones.
  if (has_year && has_day && !has_month) {
    return false;
  }
  if (has_hour && has_second && !has_minute) {
    return false;
  }
  return true;
}

}  // namespace oascpp::schema::detail
