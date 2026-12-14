/**
 * @file formats.hpp
 * @brief Opt-in FormatChecker for standard JSON Schema formats, without <regex>.
 *
 * The `regex` format takes a pluggable predicate, so callers can supply
 * std::regex, RE2, or nothing at all. Unknown formats return true, as required
 * by the specification.
 */

#pragma once

#include <functional>
#include <oascpp/schema/detail/format_date_time.hpp>
#include <oascpp/schema/detail/format_network.hpp>
#include <oascpp/schema/detail/format_pointer.hpp>
#include <oascpp/schema/validator.hpp>
#include <string_view>
#include <utility>

namespace oascpp::schema {

/** @brief Predicate that returns true when a string is a valid regular expression. */
using RegexValidator = std::function<bool(std::string_view)>;

// `regex_validator` decides the `regex` format; pass regex::is_valid_ecma_262() from
// oascpp/regex/ecma_262.hpp for ECMA-262 syntax, or leave it empty to accept all.
[[nodiscard]] inline FormatChecker make_default_format_checker(RegexValidator regex_validator = RegexValidator()) {
  return [regex_validator = std::move(regex_validator)](std::string_view format, std::string_view value) {
    if (format == "date") {
      return detail::is_valid_date(value);
    }
    if (format == "time") {
      return detail::is_valid_time(value);
    }
    if (format == "date-time") {
      return detail::is_valid_date_time(value);
    }
    if (format == "duration") {
      return detail::is_valid_duration(value);
    }
    if (format == "email" || format == "idn-email") {
      return detail::is_valid_email(value);
    }
    if (format == "hostname" || format == "idn-hostname") {
      return detail::is_valid_hostname(value);
    }
    if (format == "ipv4") {
      return detail::is_valid_ipv4(value);
    }
    if (format == "ipv6") {
      return detail::is_valid_ipv6(value);
    }
    if (format == "uuid") {
      return detail::is_valid_uuid(value);
    }
    if (format == "uri") {
      return detail::is_valid_uri(value);
    }
    if (format == "uri-reference" || format == "iri" || format == "iri-reference") {
      return detail::is_valid_uri_reference(value, format == "iri");
    }
    if (format == "json-pointer") {
      return detail::is_valid_json_pointer(value);
    }
    if (format == "relative-json-pointer") {
      return detail::is_valid_relative_json_pointer(value);
    }
    if (format == "regex") {
      return regex_validator ? regex_validator(value) : true;
    }
    return true;
  };
}

/**
 * @brief Returns ValidationOptions with standard format checking enabled, without <regex>.
 * @note Does not set pattern_matcher; schemas using `pattern` use the ECMA-262 table
 *       compiled with the schema. Unsupported patterns still report
 *       ValidationStatus::incomplete.
 */
[[nodiscard]] inline ValidationOptions make_format_validation_options(
    RegexValidator regex_validator = RegexValidator()) {
  ValidationOptions opts;
  opts.format_checker = make_default_format_checker(std::move(regex_validator));
  opts.format_assertion = true;
  return opts;
}

}  // namespace oascpp::schema
