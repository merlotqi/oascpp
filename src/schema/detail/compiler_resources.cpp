/**
 * @file compiler_resources.cpp
 * @brief Resource discovery, external document loading, and anchor finalisation.
 *
 * A resource is a subtree that establishes its own base URI via $id, or the
 * document root when no $id is present. It owns the dialect, the vocabulary set,
 * and the anchor tables that apply inside it, which is why every schema node has
 * to be assigned to exactly one resource before any keyword is read.
 *
 * Discovery is idempotent per subtree: a document may be registered after part
 * of it was already reached through a $ref, and the second walk must not create
 * duplicate resources or anchors.
 */

#include <utility>

#include "../../detail/uri.hpp"
#include "compiler_impl.hpp"

namespace oascpp::schema {
namespace {

// Keywords whose value is a single schema. `items` also appears here because
// draft 4 through 7 spell tuples as an array of schemas.
constexpr const char* kSingleSchemaKeywords[] = {
    "additionalProperties",  "propertyNames",    "items", "contains", "not", "if", "then", "else", "contentSchema",
    "unevaluatedProperties", "unevaluatedItems",
};

// Keywords whose value is an array of schemas.
constexpr const char* kSchemaArrayKeywords[] = {
    "allOf", "anyOf", "oneOf", "prefixItems", "items",
};

// Keywords whose value is an object mapping names to schemas.
constexpr const char* kSchemaMapKeywords[] = {
    "$defs", "definitions", "properties", "patternProperties", "dependentSchemas",
};

constexpr bool is_ascii_alpha(char ch) noexcept { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); }

constexpr bool is_ascii_digit(char ch) noexcept { return ch >= '0' && ch <= '9'; }

bool has_non_empty_fragment(std::string_view uri) noexcept {
  const std::size_t hash = uri.find('#');
  return hash != std::string_view::npos && hash + 1 < uri.size();
}

// JSON Schema 2020-12 §8.2.2: ^[A-Za-z_][A-Za-z0-9._-]*$
bool is_valid_anchor_2020_12(std::string_view name) noexcept {
  if (name.empty()) {
    return false;
  }
  const char first = name[0];
  if (!is_ascii_alpha(first) && first != '_') {
    return false;
  }
  for (std::size_t i = 1; i < name.size(); ++i) {
    const char ch = name[i];
    if (!is_ascii_alpha(ch) && !is_ascii_digit(ch) && ch != '.' && ch != '_' && ch != '-') {
      return false;
    }
  }
  return true;
}

// JSON Schema 2019-09 §8.2.3: ^[A-Za-z][A-Za-z0-9._:-]*$
bool is_valid_anchor_2019_09(std::string_view name) noexcept {
  if (name.empty() || !is_ascii_alpha(name[0])) {
    return false;
  }
  for (std::size_t i = 1; i < name.size(); ++i) {
    const char ch = name[i];
    if (!is_ascii_alpha(ch) && !is_ascii_digit(ch) && ch != '.' && ch != '_' && ch != ':' && ch != '-') {
      return false;
    }
  }
  return true;
}

bool is_valid_anchor(Dialect dialect, std::string_view name) noexcept {
  if (dialect == Dialect::draft2019_09) {
    return is_valid_anchor_2019_09(name);
  }
  return is_valid_anchor_2020_12(name);
}

bool forbids_id_fragment(Dialect dialect) noexcept {
  return dialect == Dialect::draft2020_12 || dialect == Dialect::openapi31 || dialect == Dialect::draft2019_09;
}

}  // namespace

// resources_ and resource_uris_ are parallel arrays: the URI is kept outside the
// graph because it is only needed while resolving references, never at runtime.
ResourceId SchemaCompiler::add_resource(std::uint32_t doc_index, std::uint32_t root_node_index, std::string uri) {
  SchemaResource resource;
  resource.id = static_cast<ResourceId>(schema_.resources_.size());
  resource.doc_index = doc_index;
  resource.root_node_index = root_node_index;
  schema_.resources_.push_back(resource);
  resource_uris_.push_back(uri);
  if (!uri.empty()) {
    resource_by_uri_.emplace(uri, resource.id);
  }
  return resource.id;
}

std::string_view SchemaCompiler::resource_base(ResourceId id) const {
  return id < resource_uris_.size() ? std::string_view(resource_uris_[id]) : std::string_view();
}

ResourceId SchemaCompiler::resource_for(std::uint32_t doc_index, std::uint32_t node_index) const {
  if (doc_index < resource_of_node_.size() && node_index < resource_of_node_[doc_index].size()) {
    const ResourceId id = resource_of_node_[doc_index][node_index];
    if (id != no_resource) {
      return id;
    }
  }
  // A node reached only through a pointer that skips the schema keywords still
  // belongs to the document's default resource.
  if (doc_index < document_root_resource_.size()) {
    return document_root_resource_[doc_index];
  }
  return 0;
}

bool SchemaCompiler::resource_assigned(std::uint32_t doc_index, std::uint32_t node_index) const {
  return doc_index < resource_of_node_.size() && node_index < resource_of_node_[doc_index].size() &&
         resource_of_node_[doc_index][node_index] != no_resource;
}

void SchemaCompiler::register_document(std::uint32_t doc_index, std::string_view uri) {
  const std::string canonical = oascpp::detail::canonical_uri(uri);
  if (document_uris_.size() <= doc_index) {
    document_uris_.resize(doc_index + 1);
  }
  document_uris_[doc_index] = canonical;
  // emplace keeps the first registration of a URI: a later document with the
  // same URI must not silently change earlier $ref targets.
  if (!canonical.empty()) {
    document_by_uri_.emplace(canonical, doc_index);
  }
}

/**
 * Single pass over one subtree, assigning every schema object it reaches to a
 * resource and recording $id / $anchor / $dynamicAnchor along the way.
 *
 * Two properties are relied on elsewhere:
 *
 *  - it only walks schema-valued keywords (kSingleSchemaKeywords and friends), so
 *    data that merely looks like a schema (an `enum` value, an `example`) never
 *    becomes a resource and never registers an anchor;
 *  - it is idempotent per subtree: a node already claimed by an earlier pass is
 *    skipped together with everything under it, which is what lets a document be
 *    added after a $ref already pulled part of it in.
 *
 * The walk is an explicit stack because a parsed document can be arbitrarily
 * deep, and resource_of_node_ only ever grows so that indices stay stable across
 * passes over the same document.
 */
void SchemaCompiler::discover_resources(std::uint32_t doc_index, ValueView subtree_root, std::string_view base_uri,
                                        ResourceId enclosing_resource) {
  if (!subtree_root.valid() || failed_) {
    return;
  }
  if (resource_of_node_.size() <= doc_index) {
    resource_of_node_.resize(doc_index + 1);
    document_root_resource_.resize(doc_index + 1, no_resource);
  }
  // Grow only: a document may be discovered one subtree at a time.
  const std::size_t node_count = schema_.document_at(doc_index).node_count();
  if (resource_of_node_[doc_index].size() < node_count) {
    resource_of_node_[doc_index].resize(node_count, no_resource);
  }
  if (resource_assigned(doc_index, subtree_root.index())) {
    return;
  }

  // A subtree root with its own $id opens a new resource; otherwise it belongs
  // to whatever resource already encloses it.
  ResourceId root_resource = enclosing_resource;
  if (subtree_root.is_object()) {
    const ValueView id = subtree_root.find("$id");
    if (id.valid()) {
      if (!id.is_string()) {
        fail(oascpp::schema::SchemaError::schema_invalid, "$id must be a string");
        return;
      }
      if (!id.as_string().empty()) {
        const std::string uri = oascpp::detail::canonical_uri(oascpp::detail::resolve_uri(base_uri, id.as_string()));
        if (!uri.empty() && uri != base_uri) {
          root_resource = add_resource(doc_index, subtree_root.index(), uri);
          resolve_resource_dialect(root_resource, subtree_root, enclosing_resource, uri);
          if (failed_) {
            return;
          }
        }
      }
    }
  }
  if (root_resource == no_resource) {
    // A document root always gets a resource of its own, so dialect and anchor
    // lookups have something to hang from even when the root is not a schema.
    const std::string uri = oascpp::detail::canonical_uri(base_uri);
    root_resource = add_resource(doc_index, subtree_root.index(), uri);
    resolve_resource_dialect(root_resource, subtree_root, enclosing_resource, uri);
    if (failed_) {
      return;
    }
  }
  if (subtree_root.is_object()) {
    const ValueView id = subtree_root.find("$id");
    if (id.valid() && id.is_string() && forbids_id_fragment(schema_.resources_[root_resource].dialect) &&
        has_non_empty_fragment(id.as_string())) {
      fail(oascpp::schema::SchemaError::schema_invalid, "$id must not contain a non-empty fragment");
      return;
    }
  }
  if (document_root_resource_[doc_index] == no_resource) {
    document_root_resource_[doc_index] = root_resource;
  }

  struct Pending {
    ValueView view;
    ResourceId resource;
  };

  std::vector<Pending> pending;
  pending.push_back({subtree_root, root_resource});
  while (!pending.empty()) {
    const Pending current = pending.back();
    pending.pop_back();
    const ValueView view = current.view;
    if (!view.valid() || (!view.is_object() && !view.is_boolean())) {
      continue;
    }
    if (view != subtree_root && resource_assigned(doc_index, view.index())) {
      // Another discovery pass already claimed this subtree.
      continue;
    }

    ResourceId resource = current.resource;
    if (view.is_object()) {
      // The subtree root's $id was already folded into root_resource above.
      if (!(view == subtree_root)) {
        const ValueView id = view.find("$id");
        if (id.valid()) {
          if (!id.is_string()) {
            fail(oascpp::schema::SchemaError::schema_invalid, "$id must be a string");
            return;
          }
          if (!id.as_string().empty()) {
            std::string uri =
                oascpp::detail::canonical_uri(oascpp::detail::resolve_uri(resource_base(resource), id.as_string()));
            if (!uri.empty() && uri != resource_base(resource)) {
              const ResourceId enclosing = resource;
              resource = add_resource(doc_index, view.index(), uri);
              resolve_resource_dialect(resource, view, enclosing, uri);
              if (failed_) {
                return;
              }
            }
          }
          if (forbids_id_fragment(schema_.resources_[resource].dialect) && has_non_empty_fragment(id.as_string())) {
            fail(oascpp::schema::SchemaError::schema_invalid, "$id must not contain a non-empty fragment");
            return;
          }
        }
      }

      const Dialect resource_dialect = schema_.resources_[resource].dialect;
      const ValueView anchor = view.find("$anchor");
      if (anchor.valid()) {
        if (!anchor.is_string()) {
          fail(oascpp::schema::SchemaError::schema_invalid, "$anchor must be a string");
          return;
        }
        if (!is_valid_anchor(resource_dialect, anchor.as_string())) {
          fail(oascpp::schema::SchemaError::schema_invalid, "$anchor has invalid syntax");
          return;
        }
        pending_anchors_.push_back({resource, std::string(anchor.as_string()), DocumentRef{doc_index, view.index()}});
      }
      const ValueView dynamic_anchor = view.find("$dynamicAnchor");
      if (dynamic_anchor.valid()) {
        if (!dynamic_anchor.is_string()) {
          fail(oascpp::schema::SchemaError::schema_invalid, "$dynamicAnchor must be a string");
          return;
        }
        if (!is_valid_anchor_2020_12(dynamic_anchor.as_string())) {
          fail(oascpp::schema::SchemaError::schema_invalid, "$dynamicAnchor has invalid syntax");
          return;
        }
        pending_dynamic_anchors_.push_back(
            {resource, std::string(dynamic_anchor.as_string()), DocumentRef{doc_index, view.index()}});
      }
    }

    resource_of_node_[doc_index][view.index()] = resource;

    if (!view.is_object()) {
      continue;
    }
    for (const char* keyword : kSingleSchemaKeywords) {
      const ValueView child = view.find(keyword);
      if (child.valid() && (child.is_object() || child.is_boolean())) {
        pending.push_back({child, resource});
      }
    }
    for (const char* keyword : kSchemaArrayKeywords) {
      const ValueView child = view.find(keyword);
      if (child.valid() && child.is_array()) {
        for (const ValueView element : child) {
          pending.push_back({element, resource});
        }
      }
    }
    for (const char* keyword : kSchemaMapKeywords) {
      const ValueView child = view.find(keyword);
      if (child.valid() && child.is_object()) {
        for (const ValueView member : child) {
          pending.push_back({member, resource});
        }
      }
    }
  }
}

bool SchemaCompiler::find_anchor(ResourceId resource, std::string_view name, DocumentRef& out_target) const {
  for (const PendingAnchor& anchor : pending_anchors_) {
    if (anchor.resource == resource && anchor.name == name) {
      out_target = anchor.target;
      return true;
    }
  }
  // A plain $ref may also target a $dynamicAnchor in the same resource; that
  // is its static resolution, distinct from $dynamicRef dispatch.
  for (const PendingAnchor& anchor : pending_dynamic_anchors_) {
    if (anchor.resource == resource && anchor.name == name) {
      out_target = anchor.target;
      return true;
    }
  }
  return false;
}

bool SchemaCompiler::find_dynamic_anchor(ResourceId resource, std::string_view name, DocumentRef& out_target) const {
  for (const PendingAnchor& anchor : pending_dynamic_anchors_) {
    if (anchor.resource == resource && anchor.name == name) {
      out_target = anchor.target;
      return true;
    }
  }
  return false;
}

ResourceId SchemaCompiler::load_document(const std::string& canonical_uri) {
  const auto known = resource_by_uri_.find(canonical_uri);
  if (known != resource_by_uri_.end()) {
    return known->second;
  }
  const auto known_document = document_by_uri_.find(canonical_uri);
  if (known_document != document_by_uri_.end()) {
    const std::uint32_t index = known_document->second;
    return index < document_root_resource_.size() ? document_root_resource_[index] : no_resource;
  }

  std::shared_ptr<const ParsedDocument> document;
  // Registry first: it is the caller's explicit "these documents are already in
  // memory" channel, so it must win over the loader's implicit fetch.
  if (options_.registry != nullptr) {
    document = options_.registry->find(canonical_uri);
  }
  if (document == nullptr && options_.document_loader) {
    // A loader error is intentionally swallowed: the reference that triggered the
    // load reports unresolved_reference with its own $ref text, which is more
    // actionable than a bare fetch failure.
    Result<std::shared_ptr<const ParsedDocument>> loaded = options_.document_loader(canonical_uri);
    if (loaded) {
      document = std::move(loaded.value());
    }
  }
  if (document == nullptr) {
    return no_resource;
  }

  if (schema_.documents_.size() >= options_.max_documents) {
    fail(oascpp::schema::SchemaError::schema_invalid,
         "max_documents (" + std::to_string(options_.max_documents) + ") exceeded");
    return no_resource;
  }

  const std::uint32_t doc_index = static_cast<std::uint32_t>(schema_.documents_.size());
  const ValueView root = document->root();
  schema_.documents_.push_back(std::move(document));

  build_source_locations(doc_index, root);
  register_document(doc_index, canonical_uri);
  discover_resources(doc_index, root, canonical_uri, no_resource);
  if (failed_) {
    return no_resource;
  }

  const ResourceId root_resource =
      doc_index < document_root_resource_.size() ? document_root_resource_[doc_index] : no_resource;
  // A document fetched by URI must stay reachable under that URI even when its
  // root $id says something else.
  if (root_resource != no_resource && !canonical_uri.empty()) {
    resource_by_uri_.emplace(canonical_uri, root_resource);
  }
  return root_resource;
}

/**
 * Turns recorded anchors into runtime lookup tables.
 *
 * Both loops are index loops on purpose: compiling an anchor target can load
 * another document, which contributes more anchors to the very vectors being
 * walked. Each resource's anchors are collected locally and then appended to
 * members_ in one contiguous block, so a resource addresses its anchors by
 * (off, count) like every other run in the graph.
 */
void SchemaCompiler::finalize_resources() {
  if (failed_) {
    return;
  }
  std::vector<std::vector<MemberEntry>> anchors(schema_.resources_.size());
  std::vector<std::vector<MemberEntry>> dynamic_anchors(schema_.resources_.size());

  // Index loops: compiling an anchor target can pull in further documents, and
  // those in turn contribute anchors that must be finalized too.
  for (std::size_t index = 0; index < pending_anchors_.size(); ++index) {
    const PendingAnchor& anchor = pending_anchors_[index];
    if (anchors.size() <= anchor.resource) {
      anchors.resize(anchor.resource + 1);
      dynamic_anchors.resize(anchor.resource + 1);
    }
    MemberEntry entry;
    append_text(entry.key_off, entry.key_len, anchor.name);
    entry.schema = compile_schema_in(anchor.target.doc_index, schema_.value_view(anchor.target));
    if (failed_) {
      return;
    }
    anchors[anchor.resource].push_back(entry);
  }

  for (std::size_t index = 0; index < pending_dynamic_anchors_.size(); ++index) {
    const PendingAnchor& anchor = pending_dynamic_anchors_[index];
    if (dynamic_anchors.size() <= anchor.resource) {
      anchors.resize(anchor.resource + 1);
      dynamic_anchors.resize(anchor.resource + 1);
    }
    MemberEntry entry;
    append_text(entry.key_off, entry.key_len, anchor.name);
    entry.schema = compile_schema_in(anchor.target.doc_index, schema_.value_view(anchor.target));
    if (failed_) {
      return;
    }
    dynamic_anchors[anchor.resource].push_back(entry);
  }

  for (std::size_t index = 0; index < schema_.resources_.size(); ++index) {
    SchemaResource& resource = schema_.resources_[index];
    if (index < anchors.size() && !anchors[index].empty()) {
      resource.anchors.off = static_cast<std::uint32_t>(schema_.members_.size());
      resource.anchors.count = static_cast<std::uint32_t>(anchors[index].size());
      schema_.members_.insert(schema_.members_.end(), anchors[index].begin(), anchors[index].end());
    }
    if (index < dynamic_anchors.size() && !dynamic_anchors[index].empty()) {
      resource.dynamic_anchors.off = static_cast<std::uint32_t>(schema_.members_.size());
      resource.dynamic_anchors.count = static_cast<std::uint32_t>(dynamic_anchors[index].size());
      schema_.members_.insert(schema_.members_.end(), dynamic_anchors[index].begin(), dynamic_anchors[index].end());
    }
  }

  // Copy each resource URI into the text pool so resource_uri() can hand out a
  // view. The trailing NUL that makes those views safe is appended once by
  // SchemaCompileSession::finish(), after this pass and any later text appends.
  for (std::size_t index = 0; index < schema_.resources_.size(); ++index) {
    SchemaResource& resource = schema_.resources_[index];
    append_text(resource.uri_off, resource.uri_len, resource_uris_[index]);
  }
}

}  // namespace oascpp::schema
