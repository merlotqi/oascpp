#pragma once

// Minimal RFC 3986 URI support for JSON Schema reference resolution. Only the
// pieces the compiler needs are implemented: parsing, reference resolution,
// canonicalisation and percent-decoding. No I/O, no dependencies.

#include <string>
#include <string_view>

namespace oascpp::schema::detail {

struct ParsedUri {
  std::string scheme;
  std::string authority;
  std::string path;
  std::string query;
  std::string fragment;
  bool has_authority = false;
  bool has_query = false;
  bool has_fragment = false;
};

[[nodiscard]] ParsedUri parse_uri(std::string_view input);
[[nodiscard]] std::string remove_dot_segments(std::string_view path);
[[nodiscard]] std::string resolve_uri(std::string_view base, std::string_view reference);
[[nodiscard]] std::string canonical_uri(std::string_view uri);
[[nodiscard]] std::string_view uri_fragment(std::string_view uri) noexcept;
[[nodiscard]] bool has_uri_fragment(std::string_view uri) noexcept;
[[nodiscard]] std::string percent_decode(std::string_view input);

}  // namespace oascpp::schema::detail
