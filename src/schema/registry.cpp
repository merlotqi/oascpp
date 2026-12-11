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
  const auto found = documents_.find(oascpp::detail::canonical_uri(canonical_uri));
  return found == documents_.end() ? nullptr : found->second;
}

bool SchemaRegistry::contains(std::string_view canonical_uri) const {
  return documents_.find(oascpp::detail::canonical_uri(canonical_uri)) != documents_.end();
}

}  // namespace oascpp::schema
