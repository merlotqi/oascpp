#pragma once

// Shared ASCII character classification helpers for JSON Schema format checks.

namespace oascpp::schema::detail {

[[nodiscard]] constexpr bool is_digit(char character) noexcept { return character >= '0' && character <= '9'; }

[[nodiscard]] constexpr bool is_hex(char character) noexcept {
  return is_digit(character) || (character >= 'a' && character <= 'f') || (character >= 'A' && character <= 'F');
}

[[nodiscard]] constexpr bool is_alpha(char character) noexcept {
  return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

}  // namespace oascpp::schema::detail
