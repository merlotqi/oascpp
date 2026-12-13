/**
 * @file compiler_references.cpp
 * @brief External document loading and eager $ref chains for non-schema objects.
 *
 * The schema compiler resolves schema $refs; this file resolves the object $refs
 * the schema compiler never sees (path items, parameters, request bodies,
 * responses, media types). Both need the same documents, so a load here also
 * registers the document with the schema session: one arena, two consumers.
 *
 * Chains are followed eagerly and iteratively, with an active set of
 * (document, node) keys. Eagerly, because an object $ref has no equivalent of the
 * schema compiler's deferred pass; with an active set, because a cycle here is a
 * real error rather than a recursive schema.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../detail/json_pointer_nav.hpp"
#include "../../detail/uri.hpp"
#include "compiler_state.hpp"

namespace oascpp::openapi::detail {

Result<std::uint32_t> OpenApiCompiler::load_external_document(const std::string& target_base,
                                                              std::string_view ref_str) {
  const auto existing = doc_by_uri_.find(target_base);
  if (existing != doc_by_uri_.end()) {
    return existing->second;
  }

  std::shared_ptr<const ParsedDocument> loaded;
  if (options_.registry != nullptr) {
    loaded = options_.registry->find(target_base);
  }
  if (loaded == nullptr && options_.document_loader) {
    Result<std::shared_ptr<const ParsedDocument>> loaded_res = options_.document_loader(target_base);
    if (loaded_res) {
      loaded = std::move(loaded_res.value());
    } else {
      return Error{
          oascpp::schema::SchemaError::unresolved_reference,
          "failed to load external OpenAPI reference " + std::string(ref_str) + ": " + loaded_res.error().message};
    }
  }
  if (loaded == nullptr) {
    return Error{oascpp::schema::SchemaError::unresolved_reference,
                 "unresolved external OpenAPI $ref: " + std::string(ref_str)};
  }

  // The schema session and this compiler both need the document: the session
  // compiles its schemas, while this class resolves non-schema objects.
  const ParsedDocument* raw_ptr = loaded.get();
  std::shared_ptr<const ParsedDocument> kept = loaded;
  const Result<std::uint32_t> added = session_.add_document(target_base, std::move(loaded));
  if (!added) {
    return added.error();
  }
  const std::uint32_t doc_index = added.value();
  if (doc_index >= docs_.size()) {
    docs_.resize(static_cast<std::size_t>(doc_index) + 1, nullptr);
    owned_docs_.resize(static_cast<std::size_t>(doc_index) + 1);
    doc_uris_.resize(static_cast<std::size_t>(doc_index) + 1);
  }
  if (docs_[doc_index] == nullptr) {
    docs_[doc_index] = raw_ptr;
    owned_docs_[doc_index] = std::move(kept);
    doc_uris_[doc_index] = target_base;
  }
  doc_by_uri_[target_base] = doc_index;
  return doc_index;
}

// Only JSON Pointer fragments are legal for object references; anchors and bare
// names belong to the schema resolver, so a "#anchor" here is a hard error rather
// than a fallback.
Result<void> OpenApiCompiler::resolve_ref_object(std::uint32_t doc_index, ValueView obj, std::uint32_t& out_doc,
                                                 ValueView& out_view) {
  // Non-schema $ref chains are followed eagerly. The active set catches cycles
  // that the schema compiler's memoisation would otherwise hide.
  std::vector<std::uint64_t> active;
  while (obj.valid() && obj.is_object()) {
    const ValueView ref_val = obj.find("$ref");
    if (!ref_val.valid()) {
      break;
    }
    if (!ref_val.is_string()) {
      return Error{CoreError::invalid_type, "$ref must be a string"};
    }
    const std::uint64_t key = (static_cast<std::uint64_t>(doc_index) << 32) | obj.index();
    if (std::find(active.begin(), active.end(), key) != active.end()) {
      return Error{CoreError::circular_reference,
                   "circular OpenAPI $ref detected: " + std::string(ref_val.as_string())};
    }
    if (active.size() >= options_.max_depth) {
      return Error{CoreError::max_depth_exceeded, "OpenAPI $ref nesting exceeds max_depth"};
    }
    active.push_back(key);

    const std::string_view ref_str = ref_val.as_string();
    if (ref_str.empty()) {
      return Error{oascpp::schema::SchemaError::unresolved_reference, "empty OpenAPI $ref"};
    }

    const std::string resolved = oascpp::detail::resolve_uri(doc_uris_[doc_index], ref_str);
    const std::string target_base = oascpp::detail::canonical_uri(resolved);
    const std::string_view fragment = oascpp::detail::uri_fragment(resolved);

    std::uint32_t target_doc = doc_index;
    if (!target_base.empty() && target_base != doc_uris_[doc_index]) {
      const Result<std::uint32_t> loaded_doc = load_external_document(target_base, ref_str);
      if (!loaded_doc) {
        return loaded_doc.error();
      }
      target_doc = loaded_doc.value();
    }

    if (target_doc >= docs_.size() || docs_[target_doc] == nullptr) {
      return Error{oascpp::schema::SchemaError::unresolved_reference,
                   "missing document for OpenAPI $ref: " + std::string(ref_str)};
    }

    ValueView target = docs_[target_doc]->root();
    if (!fragment.empty()) {
      // OpenAPI object references use JSON Pointer fragments only; anchors and
      // plain names belong to the schema compiler's resolver.
      if (fragment.front() != '/') {
        return Error{oascpp::schema::SchemaError::unresolved_reference,
                     "OpenAPI $ref fragment must be a JSON Pointer: " + std::string(ref_str)};
      }
      target = oascpp::detail::resolve_pointer_fragment(target, fragment);
      if (!target.valid()) {
        return Error{oascpp::schema::SchemaError::unresolved_reference,
                     "unresolved OpenAPI $ref: " + std::string(ref_str)};
      }
    }

    if (!target.valid()) {
      return Error{oascpp::schema::SchemaError::unresolved_reference,
                   "unresolved OpenAPI $ref: " + std::string(ref_str)};
    }
    doc_index = target_doc;
    obj = target;
  }

  if (!obj.valid() || !obj.is_object()) {
    return Error{CoreError::invalid_type, "OpenAPI object must be a JSON object"};
  }
  out_doc = doc_index;
  out_view = obj;
  return Result<void>{};
}

}  // namespace oascpp::openapi::detail
