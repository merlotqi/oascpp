/**
 * @file formats.hpp
 * @brief Opt-in format evaluation for JSON Schema and OpenAPI formats, without <regex>.
 *
 * The evaluator distinguishes valid, invalid and unsupported. Under
 * format-assertion, unknown formats fail and formats that need an implementation
 * this module does not provide (IDN and IRI) mark validation incomplete.
 */

#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <oascpp/schema/detail/format_date_time.hpp>
#include <oascpp/schema/detail/format_network.hpp>
#include <oascpp/schema/detail/format_pointer.hpp>
#include <oascpp/schema/validator.hpp>
#include <string_view>
#include <utility>

namespace oascpp::schema {

/** @brief Predicate that returns true when a string is a valid regular expression. */
using RegexValidator = std::function<bool(std::string_view)>;

namespace detail {

[[nodiscard]] inline bool is_base64(std::string_view value) {
  if (value.size() % 4 != 0) {
    return false;
  }
  std::size_t padding = 0;
  for (std::size_t index = 0; index < value.size(); ++index) {
    const char character = value[index];
    if (character == '=') {
      if (index + 2 < value.size()) {
        return false;
      }
      ++padding;
      if (padding > 2) {
        return false;
      }
      continue;
    }
    if (padding != 0) {
      return false;
    }
    if (!is_alpha(character) && !is_digit(character) && character != '+' && character != '/') {
      return false;
    }
  }
  return true;
}

[[nodiscard]] inline bool is_int32(ValueView value) noexcept {
  if (!value.is_number()) {
    return false;
  }
  const NumberView number = value.as_number();
  if (!number.is_integer) {
    // JSON Schema treats an integral real (42.0) as an integer, so int32 must
    // agree instead of rejecting every real-typed node.
    const double real = number.as_real;
    if (!std::isfinite(real) || std::floor(real) != real) {
      return false;
    }
    return real >= static_cast<double>(std::numeric_limits<std::int32_t>::min()) &&
           real <= static_cast<double>(std::numeric_limits<std::int32_t>::max());
  }
  if (number.is_unsigned) {
    return number.as_unsigned <= static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max());
  }
  return number.as_signed >= std::numeric_limits<std::int32_t>::min() &&
         number.as_signed <= std::numeric_limits<std::int32_t>::max();
}

[[nodiscard]] inline bool is_int64(ValueView value) noexcept {
  if (!value.is_number()) {
    return false;
  }
  const NumberView number = value.as_number();
  if (!number.is_integer) {
    const double real = number.as_real;
    if (!std::isfinite(real) || std::floor(real) != real) {
      return false;
    }
    // 2^63 is exactly representable in binary64; int64_max is not.
    return real >= -9223372036854775808.0 && real < 9223372036854775808.0;
  }
  return !number.is_unsigned ||
         number.as_unsigned <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
}

[[nodiscard]] inline FormatResult evaluate_string_format(std::string_view format, std::string_view value,
                                                         const RegexValidator& regex_validator) {
  if (format == "date") {
    return is_valid_date(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "time") {
    return is_valid_time(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "date-time") {
    return is_valid_date_time(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "duration") {
    return is_valid_duration(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "email") {
    return is_valid_email(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "hostname") {
    return is_valid_hostname(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "ipv4") {
    return is_valid_ipv4(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "ipv6") {
    return is_valid_ipv6(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "uuid") {
    return is_valid_uuid(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "uri") {
    return is_valid_uri(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "uri-reference") {
    return is_valid_uri_reference(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "json-pointer") {
    return is_valid_json_pointer(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "relative-json-pointer") {
    return is_valid_relative_json_pointer(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "regex") {
    return regex_validator ? (regex_validator(value) ? FormatResult::valid : FormatResult::invalid)
                           : FormatResult::unsupported;
  }
  if (format == "byte") {
    return is_base64(value) ? FormatResult::valid : FormatResult::invalid;
  }
  if (format == "binary" || format == "password") {
    return FormatResult::valid;
  }
  if (format == "idn-email" || format == "idn-hostname" || format == "iri" || format == "iri-reference" ||
      format == "uri-template") {
    return FormatResult::unsupported;
  }
  if (format == "int32" || format == "int64" || format == "float" || format == "double") {
    // Numeric OpenAPI formats do not constrain string instances (for example a
    // union type ["integer", "string"] carrying format int32).
    return FormatResult::valid;
  }
  return FormatResult::invalid;
}

}  // namespace detail

/**
 * @brief Returns the tri-state evaluator for standard formats and OpenAPI scalar formats.
 * @note Pass regex::is_valid_ecma_262 from oascpp/regex/ecma_262.hpp for the
 *       `regex` format. Without it, that format is unsupported rather than valid.
 */
[[nodiscard]] inline FormatEvaluator make_default_format_evaluator(RegexValidator regex_validator = RegexValidator()) {
  return [regex_validator = std::move(regex_validator)](std::string_view format, ValueView value) {
    if (value.is_string()) {
      return detail::evaluate_string_format(format, value.as_string(), regex_validator);
    }
    if (format == "int32") {
      return value.is_number() ? (detail::is_int32(value) ? FormatResult::valid : FormatResult::invalid)
                               : FormatResult::valid;
    }
    if (format == "int64") {
      return value.is_number() ? (detail::is_int64(value) ? FormatResult::valid : FormatResult::invalid)
                               : FormatResult::valid;
    }
    if (format == "float" || format == "double") {
      return FormatResult::valid;
    }
    return FormatResult::valid;
  };
}

/**
 * @brief Returns the legacy boolean checker backed by make_default_format_evaluator().
 * @note A boolean cannot represent unsupported. Those formats return true here
 *       for source compatibility; use make_default_format_evaluator() to preserve
 *       incomplete validation.
 */
[[nodiscard]] inline FormatChecker make_default_format_checker(RegexValidator regex_validator = RegexValidator()) {
  return [regex_validator = std::move(regex_validator)](std::string_view format, std::string_view value) {
    const FormatResult result = detail::evaluate_string_format(format, value, regex_validator);
    return result != FormatResult::invalid;
  };
}

/**
 * @brief Returns ValidationOptions with standard format evaluation enabled, without <regex>.
 * @note Does not set pattern_matcher; schemas using `pattern` use the ECMA-262 table
 *       compiled with the schema. Unsupported patterns still report
 *       ValidationStatus::incomplete.
 */
[[nodiscard]] inline ValidationOptions make_format_validation_options(
    RegexValidator regex_validator = RegexValidator()) {
  ValidationOptions opts;
  opts.format_evaluator = make_default_format_evaluator(std::move(regex_validator));
  opts.format_assertion = true;
  return opts;
}

}  // namespace oascpp::schema
