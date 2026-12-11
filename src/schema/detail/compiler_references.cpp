#include <oascpp/schema/compiler.hpp>

#include "uri.hpp"

namespace oascpp::schema {
namespace {

// Appended to unresolved-reference errors raised at finish(), once every
// compiled subtree has had its chance to contribute resources and anchors.
constexpr const char* kDeferredScopeHint =
    "; anchors and $id resources are only searched in compiled schema subtrees";

}  // namespace

[[nodiscard]] SchemaId SchemaCompiler::resolve_reference(std::string_view ref, ResourceId current_resource,
                                                         bool dynamic) {
  if (ref.empty()) {
    fail(ErrorCode::unresolved_reference, "empty $ref");
    return no_schema;
  }

  const std::string base(resource_base(current_resource));
  const std::string resolved = detail::resolve_uri(base, ref);
  const std::string target_base = detail::canonical_uri(resolved);
  const std::string_view fragment = detail::uri_fragment(resolved);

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
        fail(ErrorCode::unresolved_reference,
             "cannot resolve external reference: " + std::string(ref) + kDeferredScopeHint);
        return no_schema;
      }
    }
  }
  if (target_resource >= schema_.resources_.size()) {
    fail(ErrorCode::unresolved_reference, "reference target resource is missing: " + std::string(ref));
    return no_schema;
  }

  const SchemaResource& resource = schema_.resources_[target_resource];
  const ValueView resource_root = schema_.value_view(DocumentRef{resource.doc_index, resource.root_node_index});

  if (fragment.empty()) {
    return compile_schema_in(resource.doc_index, resource_root);
  }

  if (fragment.front() == '/') {
    ValueView target = resource_root;
    std::size_t position = 0;
    while (position < fragment.size()) {
      const std::size_t start = position + 1;
      std::size_t end = fragment.find('/', start);
      if (end == std::string_view::npos) {
        end = fragment.size();
      }
      const std::string token =
          oascpp::unescape_pointer_token(detail::percent_decode(fragment.substr(start, end - start)));
      target = descend(target, token);
      if (!target.valid()) {
        fail(ErrorCode::unresolved_reference, "cannot resolve reference: " + std::string(ref));
        return no_schema;
      }
      position = end;
    }
    return compile_schema_in(resource.doc_index, target);
  }

  DocumentRef anchor_target;
  if (!find_anchor(target_resource, detail::percent_decode(fragment), anchor_target)) {
    if (defer_unresolved_refs_ && filling_node_ != no_schema) {
      pending_refs_.push_back({filling_node_, current_resource, std::string(ref), dynamic});
      return no_schema;
    }
    fail(ErrorCode::unresolved_reference, "unknown anchor: " + std::string(ref) + kDeferredScopeHint);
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
    const std::string canonical = detail::canonical_uri(base_uri);
    const auto known = resource_by_uri_.find(canonical);
    if (known == resource_by_uri_.end()) {
      fail(ErrorCode::unresolved_reference, "unknown base URI: " + std::string(base_uri));
      return no_schema;
    }
    current = known->second;
  }
  if (current == no_resource) {
    fail(ErrorCode::unresolved_reference, "session has no schema resource for the base URI");
    return no_schema;
  }
  return resolve_reference(ref, current);
}

[[nodiscard]] SchemaId SchemaCompiler::resolve_dynamic_reference(std::string_view ref, ResourceId current_resource,
                                                               std::string& out_dynamic_anchor, bool& out_dispatch) {
  out_dispatch = false;
  out_dynamic_anchor.clear();
  if (ref.empty()) {
    fail(ErrorCode::unresolved_reference, "empty $dynamicRef");
    return no_schema;
  }

  const std::string base(resource_base(current_resource));
  const std::string resolved = detail::resolve_uri(base, ref);
  const std::string target_base = detail::canonical_uri(resolved);
  const std::string_view fragment = detail::uri_fragment(resolved);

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
      const std::string name = detail::percent_decode(fragment);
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

  return resolve_reference(ref, current_resource, true);
}

[[nodiscard]] ValueView SchemaCompiler::descend(ValueView container, const std::string& token) {
  if (container.is_object()) {
    return container.find(token);
  }
  if (container.is_array()) {
    if (token.empty()) {
      return ValueView();
    }
    std::size_t index = 0;
    for (const char character : token) {
      if (character < '0' || character > '9') {
        return ValueView();
      }
      index = index * 10 + static_cast<std::size_t>(character - '0');
    }
    return container.at(index);
  }
  return ValueView();
}

}  // namespace oascpp::schema
