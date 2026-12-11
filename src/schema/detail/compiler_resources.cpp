#include <oascpp/schema/compiler.hpp>

#include <algorithm>
#include <utility>

#include "uri.hpp"

namespace oascpp::schema {
namespace {

// Keywords whose value is a single schema. `items` also appears here because
// draft 4 through 7 spell tuples as an array of schemas.
constexpr const char* kSingleSchemaKeywords[] = {
    "additionalProperties", "propertyNames",    "items",       "contains",   "not",
    "if",                   "then",             "else",        "contentSchema", "unevaluatedProperties",
    "unevaluatedItems",
};

// Keywords whose value is an array of schemas.
constexpr const char* kSchemaArrayKeywords[] = {
    "allOf",
    "anyOf",
    "oneOf",
    "prefixItems",
    "items",
};

// Keywords whose value is an object mapping names to schemas.
constexpr const char* kSchemaMapKeywords[] = {
    "$defs",
    "definitions",
    "properties",
    "patternProperties",
    "dependentSchemas",
};

}  // namespace

void SchemaCompiler::resolve_resource_dialect(ResourceId id, ValueView resource_root, ResourceId enclosing_resource,
                                              std::string_view uri) {
  if (failed_) {
    return;
  }

  Dialect dialect = Dialect::auto_detect;
  std::uint16_t vocabularies = 0;
  bool custom_meta = false;

  const ValueView declared = resource_root.is_object() ? resource_root.find("$schema") : ValueView();
  if (declared.valid() && declared.is_string()) {
    const std::string_view meta = declared.as_string();
    if (meta == "https://json-schema.org/draft/2020-12/schema" ||
        meta == "http://json-schema.org/draft/2020-12/schema") {
      dialect = Dialect::draft2020_12;
    } else if (meta == "https://spec.openapis.org/oas/3.1/dialect/base") {
      dialect = Dialect::openapi31;
    } else if (meta == "https://json-schema.org/draft/2019-09/schema") {
      dialect = Dialect::draft2019_09;
    } else if (meta == "http://json-schema.org/draft-07/schema#") {
      dialect = Dialect::draft7;
    } else {
      custom_meta = true;
    }
  }

  bool inherit_extensions = false;
  if (dialect == Dialect::auto_detect && !custom_meta) {
    if (enclosing_resource != no_resource && enclosing_resource < schema_.resources_.size()) {
      // A resource without its own $schema speaks the dialect of the resource
      // that lexically contains it.
      dialect = schema_.resources_[enclosing_resource].dialect;
      vocabularies = schema_.resources_[enclosing_resource].vocabularies;
      inherit_extensions = true;
    } else if (options_.default_dialect != Dialect::auto_detect) {
      dialect = options_.default_dialect;
    } else {
      dialect = options_.dialect == Dialect::auto_detect ? Dialect::draft2020_12 : options_.dialect;
    }
  }

  if (custom_meta) {
    // A custom meta-schema is a 2020-12 schema whose $vocabulary decides which
    // keywords are active.
    dialect = Dialect::draft2020_12;
    vocabularies = default_vocabularies(dialect);
    if (!read_meta_schema_vocabularies(id, declared.as_string(), vocabularies)) {
      return;
    }
  }
  if (vocabularies == 0) {
    vocabularies = default_vocabularies(dialect);
  }

  const DialectProfile profile = profile_for(dialect);
  if (!profile.supported) {
    fail(ErrorCode::unsupported_dialect, "unsupported dialect for resource " + std::string(uri));
    return;
  }

  if (schema_.resource_profiles_.size() <= id) {
    schema_.resource_profiles_.resize(id + 1);
  }
  schema_.resources_[id].dialect = dialect;
  schema_.resources_[id].vocabularies = vocabularies;
  schema_.resource_profiles_[id] = profile;

  // Extension activations follow the resource's dialect and $vocabulary. A
  // resource without its own $schema inherits them from its enclosing resource.
  if (resource_ext_vocabs_.size() <= id) {
    resource_ext_vocabs_.resize(id + 1);
  }
  if (inherit_extensions && enclosing_resource < resource_ext_vocabs_.size()) {
    resource_ext_vocabs_[id] = resource_ext_vocabs_[enclosing_resource];
  }
  if (dialect == Dialect::openapi31) {
    activate_extension_vocabulary(id, 0);
  }
}

void SchemaCompiler::activate_extension_vocabulary(ResourceId id, std::size_t index) {
  if (index >= all_extension_vocabularies_.size()) {
    return;
  }
  if (resource_ext_vocabs_.size() <= id) {
    resource_ext_vocabs_.resize(id + 1);
  }
  std::vector<std::size_t>& active = resource_ext_vocabs_[id];
  if (std::find(active.begin(), active.end(), index) == active.end()) {
    active.push_back(index);
  }
}

bool SchemaCompiler::read_meta_schema_vocabularies(ResourceId id, std::string_view uri,
                                                     std::uint16_t& out_vocabularies) {
  const std::string canonical = detail::canonical_uri(uri);
  std::shared_ptr<const ParsedDocument> meta;
  if (options_.registry != nullptr) {
    meta = options_.registry->find(canonical);
  }
  if (meta == nullptr && options_.document_loader) {
    Result<std::shared_ptr<const ParsedDocument>> loaded = options_.document_loader(canonical);
    if (loaded) {
      meta = std::move(loaded.value());
    }
  }
  if (meta == nullptr) {
    fail(ErrorCode::unsupported_dialect, "cannot resolve $schema: " + std::string(uri));
    return false;
  }

  const ValueView meta_root = meta->root();
  const ValueView vocabulary = meta_root.is_object() ? meta_root.find("$vocabulary") : ValueView();
  if (!vocabulary.valid() || !vocabulary.is_object()) {
    return true;
  }

  std::uint16_t active = 0;
  for (const ValueView member : vocabulary) {
    const std::uint16_t bit = vocabulary_bit(member.key());
    const bool required = member.is_boolean() && member.as_boolean();
    if (bit == vocab_none) {
      // It may be a registered annotation-only extension vocabulary. A required
      // one that is registered is accepted; an unregistered required one fails.
      bool registered = false;
      for (std::size_t index = 0; index < all_extension_vocabularies_.size(); ++index) {
        if (all_extension_vocabularies_[index].uri == member.key()) {
          activate_extension_vocabulary(id, index);
          registered = true;
          break;
        }
      }
      if (!registered && required) {
        fail(ErrorCode::unsupported_dialect, "unknown required vocabulary: " + std::string(member.key()));
        return false;
      }
      continue;
    }
    active |= bit;
  }
  out_vocabularies = active;
  return true;
}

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
  const std::string canonical = detail::canonical_uri(uri);
  if (document_uris_.size() <= doc_index) {
    document_uris_.resize(doc_index + 1);
  }
  document_uris_[doc_index] = canonical;
  if (!canonical.empty()) {
    document_by_uri_.emplace(canonical, doc_index);
  }
}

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
    if (id.valid() && id.is_string() && !id.as_string().empty()) {
      const std::string uri = detail::canonical_uri(detail::resolve_uri(base_uri, id.as_string()));
      if (!uri.empty() && uri != base_uri) {
        root_resource = add_resource(doc_index, subtree_root.index(), uri);
        resolve_resource_dialect(root_resource, subtree_root, enclosing_resource, uri);
        if (failed_) {
          return;
        }
      }
    }
  }
  if (root_resource == no_resource) {
    // A document root always gets a resource of its own, so dialect and anchor
    // lookups have something to hang from even when the root is not a schema.
    const std::string uri = detail::canonical_uri(base_uri);
    root_resource = add_resource(doc_index, subtree_root.index(), uri);
    resolve_resource_dialect(root_resource, subtree_root, enclosing_resource, uri);
    if (failed_) {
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
        if (id.valid() && id.is_string() && !id.as_string().empty()) {
          std::string uri = detail::canonical_uri(detail::resolve_uri(resource_base(resource), id.as_string()));
          if (!uri.empty() && uri != resource_base(resource)) {
            const ResourceId enclosing = resource;
            resource = add_resource(doc_index, view.index(), uri);
            resolve_resource_dialect(resource, view, enclosing, uri);
            if (failed_) {
              return;
            }
          }
        }
      }

      const ValueView anchor = view.find("$anchor");
      if (anchor.valid() && anchor.is_string()) {
        pending_anchors_.push_back({resource, std::string(anchor.as_string()), DocumentRef{doc_index, view.index()}});
      }
      const ValueView dynamic_anchor = view.find("$dynamicAnchor");
      if (dynamic_anchor.valid() && dynamic_anchor.is_string()) {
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
  if (options_.registry != nullptr) {
    document = options_.registry->find(canonical_uri);
  }
  if (document == nullptr && options_.document_loader) {
    Result<std::shared_ptr<const ParsedDocument>> loaded = options_.document_loader(canonical_uri);
    if (loaded) {
      document = std::move(loaded.value());
    }
  }
  if (document == nullptr) {
    return no_resource;
  }

  if (schema_.documents_.size() >= options_.max_documents) {
    fail(ErrorCode::schema_invalid, "max_documents (" + std::to_string(options_.max_documents) + ") exceeded");
    return no_resource;
  }

  const std::uint32_t doc_index = static_cast<std::uint32_t>(schema_.documents_.size());
  schema_.documents_.push_back(document.get());
  const ValueView root = document->root();
  schema_.owned_external_documents_.push_back(std::move(document));

  build_source_locations(doc_index, root);
  register_document(doc_index, canonical_uri);
  discover_resources(doc_index, root, canonical_uri, no_resource);
  if (failed_) {
    return no_resource;
  }

  const ResourceId root_resource = doc_index < document_root_resource_.size() ? document_root_resource_[doc_index]
                                                                             : no_resource;
  // A document fetched by URI must stay reachable under that URI even when its
  // root $id says something else.
  if (root_resource != no_resource && !canonical_uri.empty()) {
    resource_by_uri_.emplace(canonical_uri, root_resource);
  }
  return root_resource;
}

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

  // The anchor name -> SchemaId tables are read through members_, so make sure
  // text() keeps a trailing sentinel after any names appended above.
  for (std::size_t index = 0; index < schema_.resources_.size(); ++index) {
    SchemaResource& resource = schema_.resources_[index];
    append_text(resource.uri_off, resource.uri_len, resource_uris_[index]);
  }
}

}  // namespace oascpp::schema
