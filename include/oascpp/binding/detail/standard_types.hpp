/**
 * @file standard_types.hpp
 * @brief Built-in decoders for std::filesystem and std::chrono value types.
 *
 * These types are scalar leaves in the binding graph. They require no runtime
 * registration and are shared by the runtime and compile-time decoders so both
 * paths apply the same conversion and diagnostic rules.
 */

#pragma once

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <oascpp/binding/detail/decode_helpers.hpp>
#include <oascpp/binding/detail/traits.hpp>
#include <oascpp/value.hpp>
#include <string_view>
#include <type_traits>

namespace oascpp::detail {

namespace filesystem_path_detail {

// Rejects malformed UTF-8 (overlong forms, surrogates, code points above
// U+10FFFF, truncated sequences). Windows path construction converts UTF-8 to
// UTF-16 and may throw on invalid input, so validation here keeps the decode
// path total and gives the same result on every platform.
[[nodiscard]] inline bool is_valid_utf8(std::string_view text) noexcept {
  std::size_t index = 0;
  while (index < text.size()) {
    const auto lead = static_cast<unsigned char>(text[index]);
    if (lead < 0x80) {
      ++index;
      continue;
    }
    std::size_t trailing = 0;
    std::uint32_t code_point = 0;
    std::uint32_t minimum = 0;
    if ((lead & 0xE0) == 0xC0) {
      trailing = 1;
      minimum = 0x80;
      code_point = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
      trailing = 2;
      minimum = 0x800;
      code_point = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
      trailing = 3;
      minimum = 0x10000;
      code_point = lead & 0x07;
    } else {
      return false;
    }
    if (index + trailing >= text.size()) {
      return false;
    }
    for (std::size_t offset = 1; offset <= trailing; ++offset) {
      const auto next = static_cast<unsigned char>(text[index + offset]);
      if ((next & 0xC0) != 0x80) {
        return false;
      }
      code_point = (code_point << 6) | (next & 0x3F);
    }
    if (code_point < minimum || code_point > 0x10FFFF || (code_point >= 0xD800 && code_point <= 0xDFFF)) {
      return false;
    }
    index += trailing + 1;
  }
  return true;
}

}  // namespace filesystem_path_detail

[[nodiscard]] inline std::filesystem::path filesystem_path_from_utf8(std::string_view value) {
#if defined(__cpp_char8_t)
  std::u8string utf8;
  utf8.reserve(value.size());
  for (const char character : value) {
    utf8.push_back(static_cast<char8_t>(static_cast<unsigned char>(character)));
  }
  return std::filesystem::path(utf8);
#else
  return std::filesystem::u8path(value.begin(), value.end());
#endif
}

[[nodiscard]] inline bool decode_bound_filesystem_path(DecodeContext& context, ValueView input,
                                                       std::filesystem::path& output) {
  if (!input.is_string()) {
    return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a string for a filesystem path", input,
                          "string");
  }
  const std::string_view value = input.as_string();
  if (value.find('\0') != std::string_view::npos) {
    return context.report(CoreError::invalid_value, "filesystem path contains a NUL character", input,
                          "path without NUL");
  }
  if (!filesystem_path_detail::is_valid_utf8(value)) {
    return context.report(CoreError::invalid_value, "filesystem path is not valid UTF-8", input, "UTF-8 string");
  }
  output = filesystem_path_from_utf8(value);
  return true;
}

template <class Duration>
[[nodiscard]] bool decode_bound_duration(DecodeContext& context, ValueView input, Duration& output) {
  static_assert(is_bound_chrono_duration<Duration>, "decode_bound_duration requires std::chrono::duration");
  using Rep = typename Duration::rep;
  static_assert(std::is_integral_v<Rep> || std::is_floating_point_v<Rep>,
                "std::chrono::duration representation must be an arithmetic scalar");
  static_assert(!std::is_same_v<Rep, bool>, "std::chrono::duration<bool> is not supported");

  if (!input.is_number()) {
    return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a number for a chrono duration", input,
                          "number");
  }

  if constexpr (std::is_integral_v<Rep>) {
    Rep count{};
    if (!assign_integer(input.as_number(), count)) {
      return context.report(CoreError::invalid_value, "duration count cannot be represented by its representation type",
                            input, "duration count in range");
    }
    output = Duration(count);
    return true;
  } else {
    const NumberView number = input.as_number();
    const long double value = number.is_integer ? (number.is_unsigned ? static_cast<long double>(number.as_unsigned)
                                                                      : static_cast<long double>(number.as_signed))
                                                : static_cast<long double>(number.as_real);
    if (!std::isfinite(value) || value < static_cast<long double>(std::numeric_limits<Rep>::lowest()) ||
        value > static_cast<long double>(std::numeric_limits<Rep>::max())) {
      return context.report(CoreError::invalid_value, "duration count is outside the representation type range", input,
                            "finite number in range");
    }
    output = Duration(static_cast<Rep>(value));
    return true;
  }
}

namespace chrono_detail {

struct Rfc3339Parts {
  int year = 0;
  unsigned month = 0;
  unsigned day = 0;
  unsigned hour = 0;
  unsigned minute = 0;
  unsigned second = 0;
  std::uint32_t nanoseconds = 0;
  int offset_seconds = 0;
};

[[nodiscard]] inline bool parse_digits(std::string_view value, std::size_t offset, std::size_t count,
                                       unsigned& output) noexcept {
  if (offset + count > value.size()) {
    return false;
  }
  unsigned result = 0;
  for (std::size_t index = 0; index < count; ++index) {
    const char character = value[offset + index];
    if (character < '0' || character > '9') {
      return false;
    }
    result = result * 10 + static_cast<unsigned>(character - '0');
  }
  output = result;
  return true;
}

[[nodiscard]] inline bool is_leap_year(int year) noexcept {
  return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

[[nodiscard]] inline bool valid_calendar_date(int year, unsigned month, unsigned day) noexcept {
  if (month < 1 || month > 12) {
    return false;
  }
  static constexpr unsigned kDaysInMonth[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const unsigned limit = month == 2 && is_leap_year(year) ? 29 : kDaysInMonth[month - 1];
  return day >= 1 && day <= limit;
}

// Days since 1970-01-01 using the proleptic Gregorian calendar.
[[nodiscard]] inline std::int64_t days_from_civil(int year, unsigned month, unsigned day) noexcept {
  const int adjusted_year = year - (month <= 2 ? 1 : 0);
  const int era = (adjusted_year >= 0 ? adjusted_year : adjusted_year - 399) / 400;
  const unsigned year_of_era = static_cast<unsigned>(adjusted_year - era * 400);
  const unsigned month_index = month > 2 ? month - 3 : month + 9;
  const unsigned day_of_year = (153 * month_index + 2) / 5 + day - 1;
  const unsigned day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
  return static_cast<std::int64_t>(era) * 146097 + static_cast<std::int64_t>(day_of_era) - 719468;
}

[[nodiscard]] inline bool parse_rfc3339(std::string_view value, Rfc3339Parts& output) noexcept {
  // Minimal form is YYYY-MM-DDTHH:MM:SSZ.
  if (value.size() < 20 || value[4] != '-' || value[7] != '-' || (value[10] != 'T' && value[10] != 't') ||
      value[13] != ':' || value[16] != ':') {
    return false;
  }

  unsigned year = 0;
  unsigned month = 0;
  unsigned day = 0;
  unsigned hour = 0;
  unsigned minute = 0;
  unsigned second = 0;
  if (!parse_digits(value, 0, 4, year) || !parse_digits(value, 5, 2, month) || !parse_digits(value, 8, 2, day) ||
      !parse_digits(value, 11, 2, hour) || !parse_digits(value, 14, 2, minute) || !parse_digits(value, 17, 2, second)) {
    return false;
  }
  if (!valid_calendar_date(static_cast<int>(year), month, day) || hour > 23 || minute > 59 || second > 60) {
    return false;
  }

  std::size_t position = 19;
  std::uint32_t nanoseconds = 0;
  if (position < value.size() && value[position] == '.') {
    ++position;
    if (position >= value.size() || value[position] < '0' || value[position] > '9') {
      return false;
    }
    unsigned kept_digits = 0;
    while (position < value.size() && value[position] >= '0' && value[position] <= '9') {
      if (kept_digits < 9) {
        nanoseconds = nanoseconds * 10 + static_cast<std::uint32_t>(value[position] - '0');
        ++kept_digits;
      }
      ++position;
    }
    while (kept_digits < 9) {
      nanoseconds *= 10;
      ++kept_digits;
    }
  }
  if (position >= value.size()) {
    return false;
  }

  int offset_seconds = 0;
  if (value[position] == 'Z' || value[position] == 'z') {
    if (position + 1 != value.size()) {
      return false;
    }
  } else {
    if ((value[position] != '+' && value[position] != '-') || position + 6 != value.size() ||
        value[position + 3] != ':') {
      return false;
    }
    unsigned offset_hour = 0;
    unsigned offset_minute = 0;
    if (!parse_digits(value, position + 1, 2, offset_hour) || !parse_digits(value, position + 4, 2, offset_minute) ||
        offset_hour > 23 || offset_minute > 59) {
      return false;
    }
    offset_seconds = static_cast<int>(offset_hour * 60 + offset_minute) * 60;
    if (value[position] == '-') {
      offset_seconds = -offset_seconds;
    }
  }

  if (second == 60) {
    int utc_minutes = static_cast<int>(hour) * 60 + static_cast<int>(minute) - offset_seconds / 60;
    utc_minutes = ((utc_minutes % 1440) + 1440) % 1440;
    if (utc_minutes != 23 * 60 + 59) {
      return false;
    }
  }

  output.year = static_cast<int>(year);
  output.month = month;
  output.day = day;
  output.hour = hour;
  output.minute = minute;
  output.second = second;
  output.nanoseconds = nanoseconds;
  output.offset_seconds = offset_seconds;
  return true;
}

}  // namespace chrono_detail

[[nodiscard]] inline bool decode_bound_system_time_point(DecodeContext& context, ValueView input,
                                                         std::chrono::system_clock::time_point& output) {
  static_assert(is_bound_system_time_point<std::chrono::system_clock::time_point>,
                "decode_bound_system_time_point requires std::chrono::system_clock::time_point");
  if (!input.is_string()) {
    return context.report(oascpp::schema::SchemaError::type_mismatch,
                          "expected an RFC 3339 string for a system_clock time point", input, "string");
  }

  chrono_detail::Rfc3339Parts parts;
  if (!chrono_detail::parse_rfc3339(input.as_string(), parts)) {
    return context.report(CoreError::invalid_value, "value is not a valid RFC 3339 date-time", input,
                          "RFC 3339 date-time");
  }

  const std::int64_t days = chrono_detail::days_from_civil(parts.year, parts.month, parts.day);
  const std::int64_t local_seconds = days * 86400 + static_cast<std::int64_t>(parts.hour) * 3600 +
                                     static_cast<std::int64_t>(parts.minute) * 60 +
                                     static_cast<std::int64_t>(parts.second);
  const std::int64_t epoch_seconds = local_seconds - parts.offset_seconds;

  using Clock = std::chrono::system_clock;
  using Duration = Clock::duration;
  using Period = typename Duration::period;
  const long double period_scale = static_cast<long double>(Period::num) / static_cast<long double>(Period::den);
  const long double min_seconds = static_cast<long double>(Duration::min().count()) * period_scale;
  const long double max_seconds = static_cast<long double>(Duration::max().count()) * period_scale;
  const long double requested_seconds = static_cast<long double>(epoch_seconds);
  if (requested_seconds < min_seconds || requested_seconds > max_seconds) {
    return context.report(CoreError::invalid_value, "date-time is outside the system_clock range", input,
                          "date-time in system_clock range");
  }

  const Duration whole_seconds = std::chrono::duration_cast<Duration>(std::chrono::seconds(epoch_seconds));
  if (std::chrono::duration_cast<std::chrono::seconds>(whole_seconds).count() != epoch_seconds) {
    return context.report(CoreError::invalid_value, "date-time is outside the system_clock range", input,
                          "date-time in system_clock range");
  }
  const Duration fractional = std::chrono::duration_cast<Duration>(std::chrono::nanoseconds(parts.nanoseconds));
  if (fractional > Duration::zero() && whole_seconds > Duration::max() - fractional) {
    return context.report(CoreError::invalid_value, "date-time is outside the system_clock range", input,
                          "date-time in system_clock range");
  }
  output = Clock::time_point(whole_seconds + fractional);
  return true;
}

}  // namespace oascpp::detail
