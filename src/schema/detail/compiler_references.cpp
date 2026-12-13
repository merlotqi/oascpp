/**
 * @file compiler_references.cpp
 * @brief $ref and $dynamicRef resolution against discovered resources.
 *
 * A reference is resolved in four steps: resolve it against the base URI of the
 * resource it appears in, split off the fragment, locate the target resource
 * (current resource, known $id, known document, or a document fetched through the
 * registry/loader seam), then read the fragment as either a JSON Pointer or an
 * anchor name.
 *
 * A reference whose target has not been compiled yet is deferred rather than
 * failed, because entry points are registered incrementally and a later entry may
 * contribute the missing $id or anchor. finish() retries the deferred set with
 * deferral switched off, so a reference that is genuinely broken reports exactly
 * once, with a hint about the search scope.
 */

#include "../../detail/json_pointer_nav.hpp"
#include "../../detail/uri.hpp"
#include "compiler_impl.hpp"

namespace oascpp::schema {
namespace {

// Appended to unresolved-reference errors raised at finish(), once every
// compiled subtree has had its chance to contribute resources and anchors.
constexpr const char* kDeferredScopeHint = "; anchors and $id resources are only searched in compiled schema subtrees";

}  // namespace

[[nodiscard]] SchemaId SchemaCompiler::resolve_reference(std::string_view ref, ResourceId current_resource,
                                                         bool dynamic) {
  if (ref.empty()) {
    fail(oascpp::schema::SchemaError::unresolved_reference, "empty $ref");
    return no_schema;
  }

  const std::string base(resource_base(current_resource));
  const std::string resolved = oascpp::detail::resolve_uri(base, ref);
  const std::string target_base = oascpp::detail::canonical_uri(resolved);
  const std::string_view fragment = oascpp::detail::uri_fragment(resolved);

  // An empty base means the reference stays inside the current resource.
  ResourceId target_resource = current_resource;
  if (!target_base.empty()) {
    bool found = false;
    const auto known = resource_by_uri_.find(target_base);
    if (known != resource_by_uri_.end()) {
      target_resource = known->second;
      found = true;
    } else {
      const auto known_document = document_by_uri_.find(target_base);
      if (known_document != document_by_uri_.end()) {
        const std::uint32_t index = known_document->second;
        if (index < document_root_resource_.size() && document_root_resource_[index] != no_resource) {
          target_resource = document_root_resource_[index];
          found = true;
        }
      }
    }
    if (!found) {
      target_resource = load_document(target_base);
      if (target_resource == no_resource) {
        if (failed_) {
          return no_schema;
        }
        if (defer_unresolved_refs_ && filling_node_ != no_schema) {
          pending_refs_.push_back({filling_node_, current_resource, std::string(ref), dynamic});
          return no_schema;
        }
        fail(oascpp::schema::SchemaError::unresolved_reference,
             "cannot resolve external reference: " + std::string(ref) + kDeferredScopeHint);
        return no_schema;
      }
    }
  }
  if (target_resource >= schema_.resources_.size()) {
    fail(oascpp::schema::SchemaError::unresolved_reference,
         "reference target resource is missing: " + std::string(ref));
    return no_schema;
  }

  const SchemaResource& resource = schema_.resources_[target_resource];
  const ValueView resource_root = schema_.value_view(DocumentRef{resource.doc_index, resource.root_node_index});

  if (fragment.empty()) {
    return compile_schema_in(resource.doc_index, resource_root);
  }

  if (fragment.front() == '/') {
    const ValueView target = oascpp::detail::resolve_pointer_fragment(resource_root, fragment);
    if (!target.valid()) {
      fail(oascpp::schema::SchemaError::unresolved_reference, "cannot resolve reference: " + std::string(ref));
      return no_schema;
    }
    return compile_schema_in(resource.doc_index, target);
  }

  DocumentRef anchor_target;
  if (!find_anchor(target_resource, oascpp::detail::percent_decode(fragment), anchor_target)) {
    if (defer_unresolved_refs_ && filling_node_ != no_schema) {
      pending_refs_.push_back({filling_node_, current_resource, std::string(ref), dynamic});
      return no_schema;
    }
    fail(oascpp::schema::SchemaError::unresolved_reference, "unknown anchor: " + std::string(ref) + kDeferredScopeHint);
    return no_schema;
  }
  return compile_schema_in(anchor_target.doc_index, schema_.value_view(anchor_target));
}

[[nodiscard]] SchemaId SchemaCompiler::resolve_reference_from_base(std::string_view ref, std::string_view base_uri) {
  ResourceId current = no_resource;
  if (base_uri.empty()) {
    if (!document_root_resource_.empty()) {
      current = document_root_resource_.front();
    }
  } else {
    const std::string canonical = oascpp::detail::canonical_uri(base_uri);
    const auto known = resource_by_uri_.find(canonical);
    if (known == resource_by_uri_.end()) {
      fail(oascpp::schema::SchemaError::unresolved_reference, "unknown base URI: " + std::string(base_uri));
      return no_schema;
    }
    current = known->second;
  }
  if (current == no_resource) {
    fail(oascpp::schema::SchemaError::unresolved_reference, "session has no schema resource for the base URI");
    return no_schema;
  }
  return resolve_reference(ref, current);
}

[[nodiscard]] SchemaId SchemaCompiler::resolve_dynamic_reference(std::string_view ref, ResourceId current_resource,
                                                                 std::string& out_dynamic_anchor, bool& out_dispatch) {
  out_dispatch = false;
  out_dynamic_anchor.clear();
  if (ref.empty()) {
    fail(oascpp::schema::SchemaError::unresolved_reference, "empty $dynamicRef");
    return no_schema;
  }

  const std::string base(resource_base(current_resource));
  const std::string resolved = oascpp::detail::resolve_uri(base, ref);
  const std::string target_base = oascpp::detail::canonical_uri(resolved);
  const std::string_view fragment = oascpp::detail::uri_fragment(resolved);

  // A JSON Pointer fragment, or an empty one, never dispatches dynamically: the
  // reference behaves exactly like $ref.
  if (!fragment.empty() && fragment.front() != '/') {
    ResourceId target_resource = current_resource;
    if (!target_base.empty()) {
      const auto known = resource_by_uri_.find(target_base);
      if (known != resource_by_uri_.end()) {
        target_resource = known->second;
      } else {
        target_resource = load_document(target_base);
      }
    }
    if (!failed_ && target_resource != no_resource && target_resource < schema_.resources_.size()) {
      const std::string name = oascpp::detail::percent_decode(fragment);
      DocumentRef anchor_target;
      if (find_dynamic_anchor(target_resource, name, anchor_target)) {
        out_dispatch = true;
        out_dynamic_anchor = name;
      }
    }
    if (failed_) {
      return no_schema;
    }
  }

  // Static fallback: resolve_reference() also searches $dynamicAnchor names,
  // so an unknown dynamic anchor still behaves like an ordinary $ref anchor.
  return resolve_reference(ref, current_resource, true);
}

}  // namespace oascpp::schema
