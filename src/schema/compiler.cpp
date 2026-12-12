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

#include <oascpp/schema/compiler.hpp>
#include <string>
#include <utility>

#include "../detail/uri.hpp"

namespace oascpp::schema {

// One-shot path: a session is still used internally so the single-document case
// and the incremental case share exactly one code path.
Result<CompiledSchema> SchemaCompiler::compile(const ParsedDocument& document, ValueView root,
                                               const CompileOptions& options) {
  if (!root.valid()) {
    return Error{ErrorCode::schema_invalid, "schema document is empty"};
  }
  SchemaCompileSession session(document, options);
  session.start(root);
  const auto entry = session.add_entry(DocumentRef{0, root.index()});
  if (!entry) {
    return Error{entry.error().code, entry.error().message};
  }
  return std::move(session).finish();
}

SchemaCompiler::SchemaCompiler(const ParsedDocument& document, const CompileOptions& options)
    : root_document_(&document), options_(options) {
  schema_.documents_.push_back(&document);
  schema_.profile_ = profile_for(options_.dialect);
  // auto_detect has no profile of its own; the dialect is fixed once the root
  // `$schema` has been read.
  if (options_.dialect != Dialect::auto_detect && !schema_.profile_.supported) {
    fail(ErrorCode::unsupported_dialect, "this dialect is not supported yet");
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
    fail(ErrorCode::schema_invalid, "schema is missing");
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
    fail(ErrorCode::schema_invalid, "max_depth (" + std::to_string(options_.max_depth) + ") exceeded");
    return no_schema;
  }
  if (schema_.nodes_.size() >= options_.max_schemas) {
    fail(ErrorCode::schema_invalid, "max_schemas (" + std::to_string(options_.max_schemas) + ") exceeded");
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
    fail(ErrorCode::schema_invalid, "schema must be an object or a boolean");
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

SchemaCompileSession::SchemaCompileSession(const ParsedDocument& root_document, CompileOptions options)
    : compiler_(root_document, options) {}

// Idempotent by design: a session may be started explicitly with a root that is
// not the document root, and the first add_*() call otherwise starts it from the
// root document. `started_` makes the two paths converge.
void SchemaCompileSession::start(ValueView root) {
  if (started_ || compiler_.failed_) {
    return;
  }
  started_ = true;
  compiler_.active_doc_ = 0;
  if (!root.valid()) {
    compiler_.fail(ErrorCode::schema_invalid, "schema document is empty");
    return;
  }
  // Order matters: source paths, document URI and $id resources must all exist
  // before the first schema node is compiled and starts resolving references.
  compiler_.build_source_locations(0, root);
  compiler_.register_document(0, compiler_.options_.base_uri);
  compiler_.discover_resources(0, root, compiler_.options_.base_uri, no_resource);
}

void SchemaCompileSession::ensure_started() {
  if (started_ || compiler_.failed_) {
    return;
  }
  start(compiler_.root_document_->root());
}

Result<SchemaId> SchemaCompileSession::adopt(SchemaId id) {
  const DocumentRef source = compiler_.schema_.nodes_[id].source;
  const std::uint64_t key = (static_cast<std::uint64_t>(source.doc_index) << 32) | source.node_index;
  const auto inserted = entry_ids_.emplace(key, id);
  if (inserted.second) {
    compiler_.schema_.entries_.push_back(id);
  }
  if (compiler_.schema_.root_ == no_schema) {
    compiler_.schema_.root_ = id;
  }
  return inserted.first->second;
}

// Documents may be registered before or after the entries that reference them;
// discover_resources() is what makes a later registration visible, and
// resolve_pending_references() retries anything that arrived too early.
Result<std::uint32_t> SchemaCompileSession::add_document(std::string_view uri,
                                                         std::shared_ptr<const ParsedDocument> document) {
  if (finished_) {
    return Error{ErrorCode::schema_invalid, "compile session is already finished"};
  }
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  ensure_started();
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  if (document == nullptr) {
    return Error{ErrorCode::invalid_value, "external document is null"};
  }
  const ValueView root = document->root();
  if (!root.valid()) {
    return Error{ErrorCode::schema_invalid, "external document is empty"};
  }
  if (compiler_.schema_.documents_.size() >= compiler_.options_.max_documents) {
    compiler_.fail(ErrorCode::schema_invalid,
                   "max_documents (" + std::to_string(compiler_.options_.max_documents) + ") exceeded");
    return Error{compiler_.error_code_, compiler_.error_message_};
  }

  const std::string canonical = oascpp::detail::canonical_uri(uri);
  const std::uint32_t doc_index = static_cast<std::uint32_t>(compiler_.schema_.documents_.size());
  // The graph stores a raw pointer for fast lookup; the shared_ptr vector is
  // the owner and must be appended in the same order to keep indices aligned.
  compiler_.schema_.documents_.push_back(document.get());
  compiler_.schema_.owned_external_documents_.push_back(std::move(document));
  compiler_.build_source_locations(doc_index, root);
  compiler_.register_document(doc_index, canonical);
  compiler_.discover_resources(doc_index, root, canonical, no_resource);
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  const ResourceId root_resource = compiler_.document_root_resource_[doc_index];
  if (root_resource != no_resource && !canonical.empty()) {
    compiler_.resource_by_uri_.emplace(canonical, root_resource);
  }
  return doc_index;
}

Result<SchemaId> SchemaCompileSession::add_entry(DocumentRef location, std::string_view base_uri) {
  static_cast<void>(base_uri);  // An entry resolves against the resource base recorded for its document.
  if (finished_) {
    return Error{ErrorCode::schema_invalid, "compile session is already finished"};
  }
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  ensure_started();
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  if (location.doc_index >= compiler_.schema_.documents_.size()) {
    return Error{ErrorCode::invalid_value, "schema document index is out of range"};
  }
  const ValueView view = compiler_.schema_.value_view(location);
  if (!view.valid()) {
    return Error{ErrorCode::invalid_value, "schema location is missing from its document"};
  }
  const SchemaId id = compiler_.compile_schema_in(location.doc_index, view);
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  return adopt(id);
}

Result<SchemaId> SchemaCompileSession::add_entry_by_reference(std::string_view reference, std::string_view base_uri) {
  if (finished_) {
    return Error{ErrorCode::schema_invalid, "compile session is already finished"};
  }
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  ensure_started();
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  const SchemaId id = compiler_.resolve_reference_from_base(reference, base_uri);
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, compiler_.error_message_};
  }
  return adopt(id);
}

/**
 * Drains the whole session. The order is fixed:
 *
 *  1. every registered entry is compiled, so every reachable subtree has had a
 *     chance to contribute its $id resources and anchors;
 *  2. deferred $refs are retried, which can compile more nodes and queue more
 *     references, hence the index loop;
 *  3. anchors are resolved to SchemaIds for runtime $dynamicRef lookup;
 *  4. the root entry's profile and vocabularies become the graph-level ones,
 *     because profile()/vocabularies() report on the root document;
 *  5. a trailing NUL is appended so text() can always form a view from
 *     data() + offset, even for an empty span.
 */
Result<CompiledSchema> SchemaCompileSession::finish() && {
  if (finished_) {
    return Error{ErrorCode::schema_invalid, "compile session is already finished"};
  }
  finished_ = true;
  ensure_started();
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, std::move(compiler_.error_message_)};
  }
  if (compiler_.schema_.entries_.empty()) {
    return Error{ErrorCode::schema_invalid, "compile session has no entries"};
  }
  // Every entry has now been compiled, so subtrees that were only reachable
  // through a later entry have contributed their $id resources and anchors.
  compiler_.resolve_pending_references();
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, std::move(compiler_.error_message_)};
  }
  compiler_.finalize_resources();
  if (compiler_.failed_) {
    return Error{compiler_.error_code_, std::move(compiler_.error_message_)};
  }
  // profile() and vocabularies() keep reporting the root entry's resource.
  if (compiler_.schema_.root_ != no_schema) {
    const ResourceId root_resource = compiler_.schema_.nodes_[compiler_.schema_.root_].resource_id;
    compiler_.schema_.profile_ = compiler_.schema_.resource_profile(root_resource);
    compiler_.schema_.vocabularies_ = compiler_.schema_.resource_vocabularies(root_resource);
  }
  // Sentinel so text() can always form a valid view from data() + offset.
  compiler_.schema_.text_.push_back('\0');
  return std::move(compiler_.schema_);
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

Result<CompiledSchema> compile_schema(const ParsedDocument& document, ValueView root, const CompileOptions& options) {
  return SchemaCompiler::compile(document, root, options);
}

}  // namespace oascpp::schema
