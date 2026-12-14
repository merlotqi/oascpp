/**
 * @file presets.hpp
 * @brief ValidationOptions presets combining strict format checking and ECMA-262 regex.
 *
 * These presets use the engine compiled into the library and do not pull in <regex>.
 */

#pragma once

#include <oascpp/schema/ecma_262_regex.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/validator.hpp>

namespace oascpp::schema {

/**
 * @brief Returns ValidationOptions with ECMA-262 pattern matching and strict format assertions.
 * @note Prefer make_strict_validation_options(const CompiledSchema&) in production hot paths
 *       so regex patterns are compiled once instead of on every match.
 */
[[nodiscard]] inline ValidationOptions make_strict_validation_options() {
  return make_ecma_262_validation_options();
}

/**
 * @brief Returns ValidationOptions with all regex patterns in @p schema pre-compiled
 *        into an immutable lock-free table and strict format assertions enabled.
 * @note Reuses the immutable regex table owned by @p schema and is safe to share
 *       concurrently across threads and coroutines via const reference.
 */
[[nodiscard]] inline ValidationOptions make_strict_validation_options(const CompiledSchema& schema) {
  return make_ecma_262_validation_options(schema);
}

}  // namespace oascpp::schema
