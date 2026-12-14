/**
 * @file compiler.cpp
 * @brief Driver for lowering schema documents into the immutable graph.
 *
 * Compilation is a sequence of passes over borrowed documents, in a fixed order:
 *
 *   1. source locations (arena index -> parent + position), for schema paths;
 *   2. document registration, so pointer fragments can start from a document
 *      root that is not itself a schema;
 *   3. resource discovery, which assigns every schema object to a resource and
 *      records $id / $anchor / $dynamicAnchor;
 *   4. node compilation, which fills SchemaNode fields and resolves $ref
 *      eagerly, deferring only references whose target subtree has not been
 *      compiled yet;
 *   5. deferred reference resolution, then anchor finalisation.
 *
 * Ordering matters because each pass assumes the previous one has already made
 * its data reachable: a $ref resolved during pass 4 needs the target resource to
 * exist (pass 3), and a deferred $ref can only be retried once every entry has
 * been compiled (pass 5). See finish() for the exact contract.
 */

#include <memory>
#include <oascpp/json_pointer.hpp>
#include <oascpp/regex/detail/compiled_table.hpp>
#include <string>
#include <utility>

#include "../detail/uri.hpp"
#include "detail/compiler_impl.hpp"

namespace oascpp::schema {

// One-shot path: a session is still used internally so the single-document case
// and the incremental case share exactly one code path.
Result<CompiledSchema> SchemaCompiler::compile(std::shared_ptr<const ParsedDocument> document, ValueView root,
                                               const CompileOptions& options) {
  if (document == nullptr || !root.valid()) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "schema document is empty"};
  }
  SchemaCompileSession session(std::move(document), options);
  session.start(root);
  const auto entry = session.add_entry(DocumentRef{0, root.index()});
  if (!entry) {
    return Error{entry.error().code, entry.error().message};
  }
  return std::move(session).finish();
}

SchemaCompiler::SchemaCompiler(std::shared_ptr<const ParsedDocument> document, const CompileOptions& options)
    : root_document_(std::move(document)), options_(options) {
  schema_.documents_.push_back(root_document_);
  schema_.profile_ = profile_for(options_.dialect);
  // auto_detect has no profile of its own; the dialect is fixed once the root
  // `$schema` has been read.
  if (options_.dialect != Dialect::auto_detect && !schema_.profile_.supported) {
    fail(oascpp::schema::SchemaError::unsupported_dialect, "this dialect is not supported yet");
  }
  schema_.vocabularies_ = default_vocabularies(options_.dialect);

  // Index 0 is the built-in OAS 3.1 base vocabulary; every openapi31 resource
  // activates it without any $vocabulary declaration.
  all_extension_vocabularies_.push_back(ExtensionVocabulary{"https://spec.openapis.org/oas/3.1/vocab/base",
                                                            {"discriminator", "xml", "externalDocs", "example"}});
  all_extension_vocabularies_.insert(all_extension_vocabularies_.end(), options_.extension_vocabularies.begin(),
                                     options_.extension_vocabularies.end());
}

/**
 * Source locations are stored as (parent, position) instead of materialised path
 * strings: one arena node can be the target of several $refs, and a path string
 * per node would cost O(depth) memory each. The parent chain is walked backwards
 * on demand by source_path(), which is only reached for nodes that become
 * SchemaNodes, i.e. once per compiled schema rather than once per document node.
 *
 * The traversal is an explicit stack rather than recursion because a parsed
 * document may be arbitrarily deep and this pass runs before any max_depth check
 * could reject it.
 */
void SchemaCompiler::build_source_locations(std::uint32_t doc_index, ValueView root) {
  if (source_locations_.size() <= doc_index) {
    source_locations_.resize(doc_index + 1);
  }

  struct Pending {
    ValueView view;
    std::uint32_t parent;
    std::uint32_t position;
  };

  std::vector<SourceLocation>& locations = source_locations_[doc_index];
  locations.assign(schema_.document_at(doc_index).node_count(), SourceLocation{});

  std::vector<Pending> pending;
  pending.push_back({root, no_schema, 0});
  while (!pending.empty()) {
    Pending current = std::move(pending.back());
    pending.pop_back();
    locations[current.view.index()] = {current.parent, current.position};

    if (current.view.is_object()) {
      std::uint32_t position = 0;
      for (const ValueView member : current.view) {
        pending.push_back({member, current.view.index(), position++});
      }
    } else if (current.view.is_array()) {
      for (std::size_t index = 0; index < current.view.size(); ++index) {
        pending.push_back({current.view.at(index), current.view.index(), static_cast<std::uint32_t>(index)});
      }
    }
  }
}

// Walks the parent chain to the root, collecting tokens, then renders them
// forwards. Tokens are escaped here so the stored path is already a valid JSON
// Pointer; the validator only has to split and unescape it when reporting.
std::string SchemaCompiler::source_path(std::uint32_t doc_index, std::uint32_t source) const {
  if (doc_index >= source_locations_.size()) {
    return std::string();
  }
  const std::vector<SourceLocation>& locations = source_locations_[doc_index];
  const ParsedDocument& document = schema_.document_at(doc_index);

  std::vector<std::string> tokens;
  while (source < locations.size()) {
    const SourceLocation& location = locations[source];
    if (location.parent == no_schema) {
      break;
    }
    const ValueView parent(&document, location.parent);
    if (parent.is_object()) {
      tokens.emplace_back(ValueView(&document, source).key());
    } else {
      tokens.push_back(std::to_string(location.position));
    }
    source = location.parent;
  }

  std::string path;
  for (auto token = tokens.rbegin(); token != tokens.rend(); ++token) {
    path.push_back('/');
    append_escaped_pointer_token(path, *token);
  }
  return path;
}

// Descending into another document (through a $ref or an anchor) has to switch
// the active document for as long as the target subtree is compiled, because
// resource lookup, dialect lookup and source paths are all keyed by document.
SchemaId SchemaCompiler::compile_schema_in(std::uint32_t doc_index, ValueView view) {
  const std::uint32_t saved = active_doc_;
  active_doc_ = doc_index;
  const SchemaId id = compile_schema(view);
  active_doc_ = saved;
  return id;
}

/**
 * Memoised compile of one source schema. Three invariants make the recursion
 * safe and cheap:
 *
 *  - the memo key is (document, arena index), so the same source node always
 *    maps to the same SchemaId and two $refs to one target share a node;
 *  - the id is reserved and recorded in compiled_ *before* descending, so a
 *    self-referential $ref finds the placeholder instead of recursing forever;
 *  - the node is assembled on the stack and copied into schema_.nodes_ only
 *    after fill_node() returns. Nothing may therefore hold a reference into
 *    schema_.nodes_ across a compile_schema() call: nested compiles append to
 *    that vector and invalidate every reference into it.
 */
SchemaId SchemaCompiler::compile_schema(ValueView view) {
  if (failed_) {
    return no_schema;
  }
  if (!view.valid()) {
    fail(oascpp::schema::SchemaError::schema_invalid, "schema is missing");
    return no_schema;
  }

  const std::uint32_t source = view.index();
  // Documents are addressed by index, not by pointer, so the key stays stable
  // when the same source is reached from two different documents.
  const std::uint64_t key = (static_cast<std::uint64_t>(active_doc_) << 32) | source;
  const auto existing = compiled_.find(key);
  if (existing != compiled_.end()) {
    return existing->second;
  }
  if (depth_ >= options_.max_depth) {
    fail(CoreError::max_depth_exceeded, "max_depth (" + std::to_string(options_.max_depth) + ") exceeded");
    return no_schema;
  }
  if (schema_.nodes_.size() >= options_.max_schemas) {
    fail(oascpp::schema::SchemaError::schema_invalid,
         "max_schemas (" + std::to_string(options_.max_schemas) + ") exceeded");
    return no_schema;
  }

  if (!resource_assigned(active_doc_, source)) {
    // An entry point may live outside every subtree discovered so far. Walking
    // it lazily lets its own `$id` resources and anchors join the graph, which is
    // what makes registration order irrelevant.
    const ResourceId enclosing = resource_for(active_doc_, source);
    const std::string base = enclosing != no_resource ? std::string(resource_base(enclosing)) : std::string();
    discover_resources(active_doc_, view, base, enclosing);
    if (failed_) {
      return no_schema;
    }
  }

  // Allocate before descending so recursive references can find this node.
  const SchemaId id = static_cast<SchemaId>(schema_.nodes_.size());
  schema_.nodes_.push_back(SchemaNode{});
  compiled_.emplace(key, id);

  SchemaNode node;
  node.source = DocumentRef{active_doc_, source};
  node.resource_id = resource_for(active_doc_, source);
  if (active_doc_ < source_locations_.size() && source < source_locations_[active_doc_].size()) {
    const std::string path = source_path(active_doc_, source);
    append_text(node.schema_path_off, node.schema_path_len, path);
  }
  const ResourceId saved_resource = active_resource_;
  const SchemaId saved_filling = filling_node_;
  active_resource_ = node.resource_id;
  filling_node_ = id;
  ++depth_;
  fill_node(node, view);
  --depth_;
  filling_node_ = saved_filling;
  active_resource_ = saved_resource;
  if (failed_) {
    return no_schema;
  }
  // Write-back only after the subtree is complete; `node` is a local copy, so a
  // deferred $ref recorded during fill_node() holds `id`, not a pointer.
  schema_.nodes_[id] = node;
  return id;
}

// Boolean schemas carry no keywords: `false` collapses to a flag bit and `true`
// to an empty node. For objects, each reader checks `failed_` on entry, so the
// first malformed keyword aborts the remaining families instead of cascading.
void SchemaCompiler::fill_node(SchemaNode& node, ValueView view) {
  if (view.is_boolean()) {
    if (!view.as_boolean()) {
      node.flags |= schema_flag_false;
    }
    return;
  }
  if (!view.is_object()) {
    fail(oascpp::schema::SchemaError::schema_invalid, "schema must be an object or a boolean");
    return;
  }

  read_refs(node, view);
  if (failed_) {
    return;
  }
  // In draft4/openapi30 a $ref replaces its siblings entirely; reading them
  // would add assertions the specification says do not apply.
  if (has_keyword(node.present, Keyword::ref) && !active_profile().ref_siblings_apply) {
    return;
  }
  read_type(node, view);
  read_numeric(node, view);
  read_string_keywords(node, view);
  read_array_keywords(node, view);
  read_object_keywords(node, view);
  read_composition(node, view);
  read_value_keywords(node, view);
  read_metadata(node, view);
}

SchemaCompileSession::SchemaCompileSession(std::shared_ptr<const ParsedDocument> root_document, CompileOptions options)
    : impl_(std::make_unique<detail::SessionImpl>(std::move(root_document), options)) {}

SchemaCompileSession::SchemaCompileSession(ParsedDocument root_document, CompileOptions options)
    : SchemaCompileSession(std::make_shared<const ParsedDocument>(std::move(root_document)), std::move(options)) {}

SchemaCompileSession::~SchemaCompileSession() = default;
SchemaCompileSession::SchemaCompileSession(SchemaCompileSession&&) noexcept = default;
SchemaCompileSession& SchemaCompileSession::operator=(SchemaCompileSession&&) noexcept = default;

void SchemaCompileSession::start(ValueView root) {
  if (impl_ == nullptr || impl_->started || impl_->compiler.failed_) {
    return;
  }
  impl_->started = true;
  impl_->compiler.active_doc_ = 0;
  if (!root.valid()) {
    impl_->compiler.fail(oascpp::schema::SchemaError::schema_invalid, "schema document is empty");
    return;
  }
  impl_->compiler.build_source_locations(0, root);
  impl_->compiler.register_document(0, impl_->compiler.options_.base_uri);
  impl_->compiler.discover_resources(0, root, impl_->compiler.options_.base_uri, no_resource);
}

void SchemaCompileSession::ensure_started() {
  if (impl_ == nullptr || impl_->started || impl_->compiler.failed_) {
    return;
  }
  if (impl_->compiler.root_document_ == nullptr) {
    impl_->compiler.fail(oascpp::schema::SchemaError::schema_invalid, "schema document is null");
    return;
  }
  start(impl_->compiler.root_document_->root());
}

Result<SchemaId> SchemaCompileSession::adopt(SchemaId id) {
  const DocumentRef source = impl_->compiler.schema_.nodes_[id].source;
  const std::uint64_t key = (static_cast<std::uint64_t>(source.doc_index) << 32) | source.node_index;
  const auto inserted = impl_->entry_ids.emplace(key, id);
  if (inserted.second) {
    impl_->compiler.schema_.entries_.push_back(id);
  }
  if (impl_->compiler.schema_.root_ == no_schema) {
    impl_->compiler.schema_.root_ = id;
  }
  return inserted.first->second;
}

Result<std::uint32_t> SchemaCompileSession::add_document(std::string_view uri,
                                                         std::shared_ptr<const ParsedDocument> document) {
  if (impl_ == nullptr || impl_->finished) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "compile session is already finished"};
  }
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  ensure_started();
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  if (document == nullptr) {
    return Error{CoreError::invalid_value, "external document is null"};
  }
  const ValueView root = document->root();
  if (!root.valid()) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "external document is empty"};
  }
  if (impl_->compiler.schema_.documents_.size() >= impl_->compiler.options_.max_documents) {
    impl_->compiler.fail(oascpp::schema::SchemaError::schema_invalid,
                         "max_documents (" + std::to_string(impl_->compiler.options_.max_documents) + ") exceeded");
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }

  const std::string canonical = oascpp::detail::canonical_uri(uri);
  const std::uint32_t doc_index = static_cast<std::uint32_t>(impl_->compiler.schema_.documents_.size());
  impl_->compiler.schema_.documents_.push_back(std::move(document));
  impl_->compiler.build_source_locations(doc_index, root);
  impl_->compiler.register_document(doc_index, canonical);
  impl_->compiler.discover_resources(doc_index, root, canonical, no_resource);
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  const ResourceId root_resource = impl_->compiler.document_root_resource_[doc_index];
  if (root_resource != no_resource && !canonical.empty()) {
    impl_->compiler.resource_by_uri_.emplace(canonical, root_resource);
  }
  return doc_index;
}

Result<SchemaId> SchemaCompileSession::add_entry(DocumentRef location) {
  if (impl_ == nullptr || impl_->finished) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "compile session is already finished"};
  }
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  ensure_started();
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  if (location.doc_index >= impl_->compiler.schema_.documents_.size()) {
    return Error{CoreError::invalid_value, "schema document index is out of range"};
  }
  const ValueView view = impl_->compiler.schema_.value_view(location);
  if (!view.valid()) {
    return Error{CoreError::invalid_value, "schema location is missing from its document"};
  }
  const SchemaId id = impl_->compiler.compile_schema_in(location.doc_index, view);
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  return adopt(id);
}

Result<SchemaId> SchemaCompileSession::add_entry_by_reference(std::string_view reference, std::string_view base_uri) {
  if (impl_ == nullptr || impl_->finished) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "compile session is already finished"};
  }
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  ensure_started();
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  const SchemaId id = impl_->compiler.resolve_reference_from_base(reference, base_uri);
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, impl_->compiler.error_message_};
  }
  return adopt(id);
}

Result<CompiledSchema> SchemaCompileSession::finish() && {
  if (impl_ == nullptr || impl_->finished) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "compile session is already finished"};
  }
  impl_->finished = true;
  ensure_started();
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, std::move(impl_->compiler.error_message_)};
  }
  if (impl_->compiler.schema_.entries_.empty()) {
    return Error{oascpp::schema::SchemaError::schema_invalid, "compile session has no entries"};
  }
  impl_->compiler.resolve_pending_references();
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, std::move(impl_->compiler.error_message_)};
  }
  impl_->compiler.finalize_resources();
  if (impl_->compiler.failed_) {
    return Error{impl_->compiler.error_code_, std::move(impl_->compiler.error_message_)};
  }
  if (impl_->compiler.schema_.root_ != no_schema) {
    const ResourceId root_resource = impl_->compiler.schema_.nodes_[impl_->compiler.schema_.root_].resource_id;
    impl_->compiler.schema_.profile_ = impl_->compiler.schema_.resource_profile(root_resource);
    impl_->compiler.schema_.vocabularies_ = impl_->compiler.schema_.resource_vocabularies(root_resource);
  }
  impl_->compiler.schema_.text_.push_back('\0');
  auto& schema = impl_->compiler.schema_;
  schema.regex_table_ = std::make_shared<const regex::detail::CompiledTable>(schema.patterns());
  for (auto& node : schema.nodes_) {
    if (has_keyword(node.present, Keyword::pattern)) {
      node.pattern_id = schema.regex_table_->find(schema.text(node.pattern_off, node.pattern_len));
    }
    for (std::uint32_t i = 0; i < node.pattern_properties.count; ++i) {
      auto& entry = schema.members_[static_cast<std::size_t>(node.pattern_properties.off) + i];
      entry.regex_id = schema.regex_table_->find(schema.key(entry));
    }
  }
  return std::move(schema);
}

void SchemaCompiler::resolve_pending_references() {
  defer_unresolved_refs_ = false;
  // Index loop: resolving a target can compile new nodes, which can queue more
  // deferred references.
  for (std::size_t index = 0; index < pending_refs_.size(); ++index) {
    const PendingRef pending = pending_refs_[index];
    if (pending.owner_node >= schema_.nodes_.size()) {
      continue;
    }
    if (pending.is_dynamic) {
      std::string anchor;
      bool dispatch = false;
      const SchemaId target = resolve_dynamic_reference(pending.ref, pending.from_resource, anchor, dispatch);
      if (failed_) {
        return;
      }
      SchemaNode& node = schema_.nodes_[pending.owner_node];
      node.dynamic_ref = target;
      if (dispatch) {
        node.flags |= schema_flag_dynamic_dispatch;
        append_text(node.dynamic_anchor_off, node.dynamic_anchor_len, anchor);
      }
    } else {
      const SchemaId target = resolve_reference(pending.ref, pending.from_resource);
      if (failed_) {
        return;
      }
      schema_.nodes_[pending.owner_node].ref = target;
    }
  }
}

Result<CompiledSchema> compile_schema(std::shared_ptr<const ParsedDocument> document, ValueView root,
                                      const CompileOptions& options) {
  return SchemaCompiler::compile(std::move(document), root, options);
}

Result<CompiledSchema> compile_schema(ParsedDocument document, const CompileOptions& options) {
  auto owned = std::make_shared<const ParsedDocument>(std::move(document));
  const ValueView root = owned->root();
  return SchemaCompiler::compile(std::move(owned), root, options);
}

}  // namespace oascpp::schema
