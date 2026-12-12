/**
 * @file registry.cpp
 * @brief Caller-owned URI -> document map used as the compiler's first lookup.
 *
 * The registry is a plain map with last-write-wins semantics: add() replaces an
 * existing entry. That is deliberately different from the compiler's internal
 * resource map, which keeps the first registration so that a later document cannot
 * silently retarget an earlier $ref. Here the caller is explicit, so replacing is
 * the useful behaviour; inside the graph it would not be.
 *
 * Lookups canonicalise their argument, so a caller may pass a URI with a fragment.
 */

#include <oascpp/schema/registry.hpp>
#include <utility>

#include "../detail/uri.hpp"

namespace oascpp::schema {

Result<void> SchemaRegistry::add(std::string_view uri, std::shared_ptr<const ParsedDocument> document) {
  if (document == nullptr) {
    return Error{ErrorCode::invalid_value, "registry document is null"};
  }
  std::string canonical = oascpp::detail::canonical_uri(uri);
  if (canonical.empty()) {
    return Error{ErrorCode::invalid_value, "registry URI is empty"};
  }
  documents_[std::move(canonical)] = std::move(document);
  return {};
}

std::shared_ptr<const ParsedDocument> SchemaRegistry::find(std::string_view canonical_uri) const {
  // Canonicalising on lookup lets callers pass a full URI with a fragment;
  // the registry itself only stores document-level URIs.
  const auto found = documents_.find(oascpp::detail::canonical_uri(canonical_uri));
  return found == documents_.end() ? nullptr : found->second;
}

bool SchemaRegistry::contains(std::string_view canonical_uri) const {
  return documents_.find(oascpp::detail::canonical_uri(canonical_uri)) != documents_.end();
}

}  // namespace oascpp::schema
