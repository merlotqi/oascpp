/**
 * @file presets.hpp
 * @brief Opt-in ValidationOptions presets combining format checking and std::regex.
 *
 * This header is deliberately not compiled into the library: including it
 * pulls in <regex> via std_regex.hpp, which the core avoids on purpose.
 */

#pragma once

#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <oascpp/schema/validator.hpp>

namespace oascpp::schema {

/**
 * @brief Returns ValidationOptions with std::regex pattern matching and strict format assertions enabled.
 * @note Prefer make_strict_validation_options(const CompiledSchema&) in production hot paths
 *       so regex patterns are compiled once instead of on every match.
 */
[[nodiscard]] inline ValidationOptions make_strict_validation_options() {
  ValidationOptions opts;
  opts.pattern_matcher = make_std_regex_matcher();
  opts.format_checker = make_default_format_checker(is_valid_std_regex);
  opts.format_assertion = true;
  return opts;
}

/**
 * @brief Returns ValidationOptions with all regex patterns in @p schema pre-compiled
 *        into an immutable lock-free table and strict format assertions enabled.
 * @note Safe to share concurrently across threads and coroutines via const reference.
 */
[[nodiscard]] inline ValidationOptions make_strict_validation_options(const CompiledSchema& schema) {
  ValidationOptions opts;
  opts.pattern_matcher = make_std_regex_matcher(schema);
  opts.format_checker = make_default_format_checker(is_valid_std_regex);
  opts.format_assertion = true;
  return opts;
}

}  // namespace oascpp::schema
