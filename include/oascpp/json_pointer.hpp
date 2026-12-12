/**
 * @file json_pointer.hpp
 * @brief RFC 6901 escaping helpers for JSON Pointer reference tokens.
 */

#pragma once

// Escaping replaces '~' with "~0" and '/' with "~1". Unescaping leaves unknown
// escape sequences untouched instead of failing.

#include <string>
#include <string_view>

namespace oascpp {

/** @brief Appends @p token to @p out, escaping '~' as "~0" and '/' as "~1". */
void append_escaped_pointer_token(std::string& out, std::string_view token);

/** @brief Returns @p token as a standalone escaped reference token. */
[[nodiscard]] std::string escape_pointer_token(std::string_view token);

/** @brief Decodes "~1" and "~0"; unknown escapes are preserved and never reported as errors. */
[[nodiscard]] std::string unescape_pointer_token(std::string_view token);

}  // namespace oascpp
