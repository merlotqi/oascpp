/**
 * @file registry.hpp
 * @brief Document registry and loader seam for multi-document schema compilation.
 *
 * The core performs no I/O: callers pre-register documents or inject a
 * DocumentLoader that fetches them synchronously.
 */

#pragma once

#include <functional>
#include <memory>
#include <oascpp/result.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <unordered_map>

namespace oascpp::schema {

/** @brief Synchronous callback that loads a document by canonical URI. */
using DocumentLoader = std::function<Result<std::shared_ptr<const ParsedDocument>>(std::string_view canonical_uri)>;

/** @brief Pre-registered documents keyed by canonical URI (fragments stripped). */
class SchemaRegistry {
 public:
  // Registers a document under its canonical URI (fragment stripped). Re-adding
  // the same URI replaces the previous document.
  Result<void> add(std::string_view uri, std::shared_ptr<const ParsedDocument> document);

  [[nodiscard]] std::shared_ptr<const ParsedDocument> find(std::string_view canonical_uri) const;
  [[nodiscard]] bool contains(std::string_view canonical_uri) const;

 private:
  std::unordered_map<std::string, std::shared_ptr<const ParsedDocument>> documents_;
};

}  // namespace oascpp::schema
