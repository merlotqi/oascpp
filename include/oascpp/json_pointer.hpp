/**
 * @file json_pointer.hpp
 * @brief RFC 6901 escaping helpers for JSON Pointer reference tokens.
 */

#pragma once

// Escaping replaces '~' with "~0" and '/' with "~1". The legacy unescape helper
// is intentionally lenient for diagnostic rendering. parse_json_pointer() is
// the strict API for input that will be evaluated.

#include <oascpp/result.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp {

/** @brief Appends @p token to @p out, escaping '~' as "~0" and '/' as "~1". */
void append_escaped_pointer_token(std::string& out, std::string_view token);

/** @brief Returns @p token as a standalone escaped reference token. */
[[nodiscard]] std::string escape_pointer_token(std::string_view token);

/** @brief Decodes "~1" and "~0"; unknown escapes are preserved and never reported as errors. */
[[nodiscard]] std::string unescape_pointer_token(std::string_view token);

/** @brief A parsed RFC 6901 JSON Pointer, with decoded reference tokens. */
class JsonPointer {
 public:
  JsonPointer() = default;

  [[nodiscard]] bool empty() const noexcept { return tokens_.empty(); }
  [[nodiscard]] const std::vector<std::string>& tokens() const noexcept { return tokens_; }

 private:
  friend Result<JsonPointer> parse_json_pointer(std::string_view);
  std::vector<std::string> tokens_;
};

/**
 * @brief Parses the string form of a JSON Pointer.
 * @return The empty pointer for an empty string, or parse_error for a pointer
 *         that does not begin with '/' or contains a malformed "~" escape.
 */
[[nodiscard]] Result<JsonPointer> parse_json_pointer(std::string_view pointer);

/**
 * @brief Resolves @p pointer against @p root.
 * @return An invalid view for a missing target or a non-canonical array index.
 */
[[nodiscard]] ValueView resolve_json_pointer(ValueView root, const JsonPointer& pointer) noexcept;

}  // namespace oascpp
