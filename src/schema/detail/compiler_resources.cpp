#include <oascpp/schema/compiler.hpp>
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

void SchemaCompiler::resolve_dialect(ValueView root) {
  const ValueView schema_keyword = root.is_object() ? root.find("$schema") : ValueView();

  if (options_.dialect != Dialect::auto_detect) {
    // An explicit dialect keeps its default vocabulary set: the caller already
    // decided what to interpret.
    return;
  }

  Dialect detected = Dialect::draft2020_12;
  bool custom_meta = false;
  if (schema_keyword.valid() && schema_keyword.is_string()) {
    const std::string_view uri = schema_keyword.as_string();
    if (uri == "https://json-schema.org/draft/2020-12/schema" ||
        uri == "http://json-schema.org/draft/2020-12/schema") {
      detected = Dialect::draft2020_12;
    } else if (uri == "https://spec.openapis.org/oas/3.1/dialect/base") {
      detected = Dialect::openapi31;
    } else if (uri == "https://json-schema.org/draft/2019-09/schema") {
      detected = Dialect::draft2019_09;
    } else if (uri == "http://json-schema.org/draft-07/schema#") {
      detected = Dialect::draft7;
    } else {
      custom_meta = true;
    }
  }

  schema_.profile_ = profile_for(detected);
  if (!schema_.profile_.supported) {
    fail(ErrorCode::unsupported_dialect, "this dialect is not supported yet");
    return;
  }
  schema_.vocabularies_ = default_vocabularies(detected);

  if (custom_meta) {
    load_meta_schema_vocabularies(schema_keyword.as_string());
  }
}

void SchemaCompiler::load_meta_schema_vocabularies(std::string_view uri) {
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
    return;
  }

  const ValueView meta_root = meta->root();
  const ValueView vocabulary = meta_root.is_object() ? meta_root.find("$vocabulary") : ValueView();
  if (!vocabulary.valid() || !vocabulary.is_object()) {
    return;
  }

  std::uint16_t active = 0;
  for (const ValueView member : vocabulary) {
    const std::uint16_t bit = vocabulary_bit(member.key());
    const bool required = member.is_boolean() && member.as_boolean();
    if (bit == vocab_none) {
      if (required) {
        fail(ErrorCode::unsupported_dialect, "unknown required vocabulary: " + std::string(member.key()));
        return;
      }
      continue;
    }
    active |= bit;
  }
  schema_.vocabularies_ = active;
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

void SchemaCompiler::discover_resources(std::uint32_t doc_index, ValueView root, std::string_view base_uri) {
  if (!root.valid() || failed_) {
    return;
  }
  if (resource_of_node_.size() <= doc_index) {
    resource_of_node_.resize(doc_index + 1);
    document_root_resource_.resize(doc_index + 1, no_resource);
  }
  resource_of_node_[doc_index].assign(schema_.document_at(doc_index).node_count(), no_resource);

  std::string root_uri(base_uri);
  if (root.is_object()) {
    const ValueView id = root.find("$id");
    if (id.valid() && id.is_string() && !id.as_string().empty()) {
      root_uri = detail::canonical_uri(detail::resolve_uri(base_uri, id.as_string()));
    }
  }
  const ResourceId root_resource = add_resource(doc_index, root.index(), root_uri);
  document_root_resource_[doc_index] = root_resource;

  struct Pending {
    ValueView view;
    ResourceId resource;
  };

  std::vector<Pending> pending;
  pending.push_back({root, root_resource});
  while (!pending.empty()) {
    const Pending current = pending.back();
    pending.pop_back();
    const ValueView view = current.view;
    if (!view.valid() || (!view.is_object() && !view.is_boolean())) {
      continue;
    }

    ResourceId resource = current.resource;
    if (view.is_object()) {
      // The root's $id was already folded into root_uri above.
      if (!(view == root)) {
        const ValueView id = view.find("$id");
        if (id.valid() && id.is_string() && !id.as_string().empty()) {
          std::string uri = detail::canonical_uri(detail::resolve_uri(resource_base(resource), id.as_string()));
          if (!uri.empty() && uri != resource_base(resource)) {
            resource = add_resource(doc_index, view.index(), std::move(uri));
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

    if (resource_of_node_[doc_index][view.index()] == no_resource) {
      resource_of_node_[doc_index][view.index()] = resource;
    }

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
  discover_resources(doc_index, root, canonical_uri);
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
