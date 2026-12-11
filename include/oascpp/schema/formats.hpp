#pragma once

// Opt-in FormatChecker implementing the standard JSON Schema formats in plain
// C++17. Zero dependencies, no <regex>: the `regex` format takes a pluggable
// predicate so callers can supply std::regex, RE2, or nothing at all.
//
// Unknown formats return true, which is what the specification requires: an
// implementation must not fail a format it does not understand.

#include <functional>
#include <oascpp/schema/detail/format_date_time.hpp>
#include <oascpp/schema/detail/format_network.hpp>
#include <oascpp/schema/detail/format_pointer.hpp>
#include <oascpp/schema/validator.hpp>
#include <string_view>
#include <utility>

namespace oascpp::schema {

// `regex_validator` decides the `regex` format; pass is_valid_std_regex() from
// std_regex.hpp when std::regex is acceptable, or leave it empty to accept all.
[[nodiscard]] inline FormatChecker make_default_format_checker(
    std::function<bool(std::string_view)> regex_validator = {}) {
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

}  // namespace oascpp::schema
