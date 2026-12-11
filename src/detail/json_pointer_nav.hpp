#pragma once

// RFC 6901 JSON Pointer navigation helpers shared by the schema and OpenAPI
// compilers.

#include <oascpp/value.hpp>
#include <string_view>

namespace oascpp::detail {

// Steps one unescaped JSON Pointer reference token into `container` per
// RFC 6901 section 4. Returns an invalid ValueView when the token does not
// match or is not a valid array index.
[[nodiscard]] ValueView descend_pointer(ValueView container, std::string_view token) noexcept;

// Resolves a URI fragment containing a JSON Pointer against `root`. An empty
// fragment returns `root`; a non-empty fragment must begin with '/' and each
// segment is percent-decoded and JSON-Pointer-unescaped before descending.
[[nodiscard]] ValueView resolve_pointer_fragment(ValueView root, std::string_view fragment);

}  // namespace oascpp::detail
