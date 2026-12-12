/**
 * @file uri.hpp
 * @brief Minimal RFC 3986 support for JSON Schema reference resolution.
 *
 * Only the pieces the compilers need are implemented: parsing, reference
 * resolution, canonicalisation for registry keys, and percent-decoding. No I/O,
 * no dependencies, no normalisation beyond what $ref resolution requires.
 */

#pragma once

#include <string>
#include <string_view>

namespace oascpp::detail {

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

// Split into components (RFC 3986 section 3). Presence flags are separate from
// emptiness so that "//" keeps an authority that exists but is empty.
[[nodiscard]] ParsedUri parse_uri(std::string_view input);
// RFC 3986 section 5.2.4.
[[nodiscard]] std::string remove_dot_segments(std::string_view path);
// RFC 3986 section 5.2.2. The fragment always comes from the reference.
[[nodiscard]] std::string resolve_uri(std::string_view base, std::string_view reference);
// Registry key form: strips the fragment only. Not RFC normalisation.
[[nodiscard]] std::string canonical_uri(std::string_view uri);
[[nodiscard]] std::string_view uri_fragment(std::string_view uri) noexcept;
[[nodiscard]] bool has_uri_fragment(std::string_view uri) noexcept;
// Lenient: a malformed escape is copied through rather than rejected.
[[nodiscard]] std::string percent_decode(std::string_view input);

}  // namespace oascpp::detail
