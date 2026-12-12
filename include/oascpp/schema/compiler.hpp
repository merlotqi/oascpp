/**
 * @file compiler.hpp
 * @brief Schema compiler and incremental compile session.
 *
 * Turns schema documents into the immutable graph in compiled_schema.hpp.
 * Each source node is compiled once and memoised by arena index; $ref targets
 * are resolved eagerly, so unresolved references are compile errors and cycles
 * terminate. Source documents are borrowed and must outlive the result.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <oascpp/error.hpp>
#include <oascpp/json_pointer.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/dialect.hpp>
#include <oascpp/schema/registry.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace oascpp::schema {

// A vocabulary whose keywords are captured verbatim as annotations and never
// change validation outcome. Activation follows D7 (see
// docs/superpowers/specs/2026-12-11-schema-foundations-for-api-backends-design.md):
// the OAS 3.1 base vocabulary is built in (index 0) and every openapi31 resource
// activates it; other vocabularies activate when the resource's meta-schema lists
// their URI.
/** @brief Vocabulary whose keywords are captured as annotations, never validated. */
struct ExtensionVocabulary {
  std::string uri;
  std::vector<std::string> keywords;
};

/** @brief Limits and injection seams for schema compilation. */
struct CompileOptions {
  Dialect dialect = Dialect::draft2020_12;
  // Dialect for resources that declare no $schema. This is the hook for the
  // OpenAPI 3.1 jsonSchemaDialect field. auto_detect here means "inherit from
  // the enclosing resource, else fall back to dialect".
  Dialect default_dialect = Dialect::auto_detect;
  std::size_t max_schemas = std::size_t{1} << 20;
  std::size_t max_documents = 1024;
  std::size_t max_depth = 256;

  // Optional pre-registered documents, consulted before document_loader.
  const SchemaRegistry* registry = nullptr;
  // Synchronous, zero-I/O seam for external documents the compiler has not seen.
  DocumentLoader document_loader;
  // Base URI assumed for the root document when it has no absolute `$id`.
  std::string base_uri;
  // Registered extension vocabularies, after the built-in OAS 3.1 base one.
  std::vector<ExtensionVocabulary> extension_vocabularies;
};

/** @brief One-shot compiler for a single schema document. */
class SchemaCompiler {
 public:
  /**
   * @brief Compiles the schema at @p root into an immutable graph.
   * @param document Owning document; must outlive the returned graph.
   * @param root Schema node to compile, usually document.root().
   * @param options Dialect, limits and external-document seams.
   * @return Compiled graph, or a compile error such as unresolved_reference.
   */
  [[nodiscard]] static Result<CompiledSchema> compile(const ParsedDocument& document, ValueView root,
                                                      const CompileOptions& options = CompileOptions());

 private:
  friend class SchemaCompileSession;

  SchemaCompiler(const ParsedDocument& document, const CompileOptions& options);

  // --- driver -------------------------------------------------------------

  void build_source_locations(std::uint32_t doc_index, ValueView root);
  [[nodiscard]] std::string source_path(std::uint32_t doc_index, std::uint32_t source) const;
  [[nodiscard]] SchemaId compile_schema(ValueView view);
  // Compiles a view that lives in another document than the one being walked.
  [[nodiscard]] SchemaId compile_schema_in(std::uint32_t doc_index, ValueView view);
  void fill_node(SchemaNode& node, ValueView view);

  // --- keyword readers ----------------------------------------------------

  void read_refs(SchemaNode& node, ValueView view);

  void read_type(SchemaNode& node, ValueView view);

  void read_numeric(SchemaNode& node, ValueView view);

  void read_string_keywords(SchemaNode& node, ValueView view);

  void read_array_keywords(SchemaNode& node, ValueView view);

  void read_object_keywords(SchemaNode& node, ValueView view);

  void read_composition(SchemaNode& node, ValueView view);

  void read_value_keywords(SchemaNode& node, ValueView view);

  // Captures title/description/default/... as zero-copy annotation entries.
  void read_metadata(SchemaNode& node, ValueView view);

  // --- schema resources ---------------------------------------------------

  // Fixes the dialect and vocabulary set of one resource, following the D3 rules
  // (docs/superpowers/specs/2026-12-11-schema-foundations-for-api-backends-design.md):
  // declared $schema, else inherit from the enclosing resource, else
  // CompileOptions::default_dialect, else CompileOptions::dialect.
  void resolve_resource_dialect(ResourceId id, ValueView resource_root, ResourceId enclosing_resource,
                                std::string_view uri);

  // Reads `$vocabulary` from the meta-schema at `uri` into out_vocabularies,
  // activating registered extension vocabularies on resource `id` and rejecting
  // unknown vocabularies that are declared as required.
  [[nodiscard]] bool read_meta_schema_vocabularies(ResourceId id, std::string_view uri,
                                                   std::uint16_t& out_vocabularies);

  // Marks extension vocabulary `index` active for resource `id` (idempotent).
  void activate_extension_vocabulary(ResourceId id, std::size_t index);

  // Dialect profile of the resource currently being compiled.
  [[nodiscard]] const DialectProfile& active_profile() const noexcept {
    return schema_.resource_profile(active_resource_);
  }

  [[nodiscard]] bool vocabulary_active(std::uint16_t bit) const noexcept {
    return (schema_.resource_vocabularies(active_resource_) & bit) != 0;
  }

  // Walks the schema-valued keywords beneath one subtree, assigning every
  // schema object to a resource and recording `$id` / `$anchor` /
  // `$dynamicAnchor`. Idempotent: a subtree that already belongs to a resource
  // is not walked again. `enclosing_resource` is the resource that lexically
  // contains the subtree, or no_resource for a document root.
  void discover_resources(std::uint32_t doc_index, ValueView subtree_root, std::string_view base_uri,
                          ResourceId enclosing_resource);

  [[nodiscard]] bool resource_assigned(std::uint32_t doc_index, std::uint32_t node_index) const;

  // Records a document URI so that pointer fragments can start from its root
  // even when the root is not itself a schema resource.
  void register_document(std::uint32_t doc_index, std::string_view uri);

  [[nodiscard]] ResourceId add_resource(std::uint32_t doc_index, std::uint32_t root_node_index, std::string uri);

  [[nodiscard]] ResourceId resource_for(std::uint32_t doc_index, std::uint32_t node_index) const;

  [[nodiscard]] std::string_view resource_base(ResourceId id) const;

  // Loads an unknown document through the registry or the document loader and
  // registers its resources. Returns no_resource when neither can supply it.
  [[nodiscard]] ResourceId load_document(const std::string& canonical_uri);

  [[nodiscard]] bool find_anchor(ResourceId resource, std::string_view name, DocumentRef& out_target) const;

  [[nodiscard]] bool find_dynamic_anchor(ResourceId resource, std::string_view name, DocumentRef& out_target) const;

  // Resolves every recorded anchor to a compiled SchemaId so the validator can
  // consult resource anchor tables at runtime.
  void finalize_resources();

  // Re-resolves references that were deferred because their target had not been
  // compiled yet. Drained once at finish(), before finalize_resources().
  void resolve_pending_references();

  // --- reference resolution ----------------------------------------------

  // `dynamic` marks a deferred reference coming from a $dynamicRef, so the
  // pending pass can rebuild the dynamic dispatch flags as well.
  [[nodiscard]] SchemaId resolve_reference(std::string_view ref, ResourceId current_resource, bool dynamic = false);

  // Resolves a reference against a document base URI rather than a resource.
  [[nodiscard]] SchemaId resolve_reference_from_base(std::string_view ref, std::string_view base_uri);

  // Resolves a $dynamicRef. Sets out_dynamic_anchor when the target resource
  // declares a matching $dynamicAnchor, which makes the reference dispatch on
  // the runtime dynamic scope instead of resolving statically.
  [[nodiscard]] SchemaId resolve_dynamic_reference(std::string_view ref, ResourceId current_resource,
                                                   std::string& out_dynamic_anchor, bool& out_dispatch);

  // --- pools --------------------------------------------------------------

  [[nodiscard]] SchemaRun compile_schema_run(ValueView array, const char* keyword);

  [[nodiscard]] SchemaRun compile_name_run(ValueView array, const char* keyword);

  [[nodiscard]] SchemaRun compile_member_map(ValueView object, const char* keyword);

  [[nodiscard]] SchemaRun compile_dependent_names(ValueView object, const char* keyword);

  [[nodiscard]] SchemaRun compile_dependent_schemas(ValueView object, const char* keyword);

  void append_text(std::uint32_t& off, std::uint32_t& len, std::string_view value);

  // --- small conversions --------------------------------------------------

  [[nodiscard]] bool read_number(ValueView view, const char* keyword, NumberView& out_value);

  [[nodiscard]] bool read_unsigned(ValueView view, const char* keyword, std::uint64_t& out_value);

  [[nodiscard]] bool type_bit(std::string_view name, std::uint8_t& out_bit);

  void fail(ErrorCode code, std::string message);

  struct SourceLocation {
    std::uint32_t parent = no_schema;
    std::uint32_t position = 0;
  };

  // An anchor discovered during the resource pass; resolved to a SchemaId once
  // compilation has produced the node it points at.
  struct PendingAnchor {
    ResourceId resource = 0;
    std::string name;
    DocumentRef target;
  };

  // A reference that could not be resolved while entries were still being
  // registered. Resolution is retried at finish(), when every compiled subtree
  // has contributed its `$id` resources and anchors.
  struct PendingRef {
    SchemaId owner_node = no_schema;
    ResourceId from_resource = 0;
    std::string ref;
    bool is_dynamic = false;
  };

  const ParsedDocument* root_document_ = nullptr;
  CompileOptions options_;
  CompiledSchema schema_;

  // Document whose schema objects are currently being compiled. Reference
  // resolution switches this while descending into another document.
  std::uint32_t active_doc_ = 0;
  // Resource whose dialect/vocabularies govern the keywords being read.
  ResourceId active_resource_ = 0;

  std::unordered_map<std::uint64_t, SchemaId> compiled_;
  std::vector<std::vector<SourceLocation>> source_locations_;
  std::vector<std::vector<ResourceId>> resource_of_node_;
  std::vector<ResourceId> document_root_resource_;
  std::vector<std::string> resource_uris_;
  std::unordered_map<std::string, ResourceId> resource_by_uri_;
  std::vector<PendingAnchor> pending_anchors_;
  std::vector<PendingAnchor> pending_dynamic_anchors_;
  std::vector<PendingRef> pending_refs_;
  std::vector<std::string> document_uris_;
  std::unordered_map<std::string, std::uint32_t> document_by_uri_;
  // Built-in OAS 3.1 base vocabulary first, then CompileOptions entries.
  std::vector<ExtensionVocabulary> all_extension_vocabularies_;
  // Active extension vocabulary indices, per ResourceId.
  std::vector<std::vector<std::size_t>> resource_ext_vocabs_;

  // Node currently being filled, so a deferred $ref knows where to write its
  // resolved SchemaId later.
  SchemaId filling_node_ = no_schema;
  // True until finish() drains pending_refs_.
  bool defer_unresolved_refs_ = true;

  bool failed_ = false;
  ErrorCode error_code_ = ErrorCode::none;
  std::string error_message_;
  std::size_t depth_ = 0;
};

/**
 * @brief Incremental compiler that shares one memoised graph across entry points.
 * @note A $ref targeting an already-registered entry reuses that exact node.
 */
class SchemaCompileSession {
 public:
  explicit SchemaCompileSession(const ParsedDocument& root_document, CompileOptions options = CompileOptions());

  ~SchemaCompileSession() = default;
  SchemaCompileSession(SchemaCompileSession&&) noexcept = default;
  SchemaCompileSession& operator=(SchemaCompileSession&&) noexcept = default;
  SchemaCompileSession(const SchemaCompileSession&) = delete;
  SchemaCompileSession& operator=(const SchemaCompileSession&) = delete;

  /** @brief Registers @p document under @p uri; returns its document index. */
  [[nodiscard]] Result<std::uint32_t> add_document(std::string_view uri,
                                                   std::shared_ptr<const ParsedDocument> document);

  /**
   * @brief Compiles the schema at @p location and registers it as an entry point.
   * @note Registering the same location twice returns the same SchemaId.
   */
  [[nodiscard]] Result<SchemaId> add_entry(DocumentRef location, std::string_view base_uri = {});

  /** @brief Resolves @p reference against @p base_uri and registers the target as an entry. */
  [[nodiscard]] Result<SchemaId> add_entry_by_reference(std::string_view reference, std::string_view base_uri);

  /** @brief Finalizes the graph; the session must not be used afterwards. */
  [[nodiscard]] Result<CompiledSchema> finish() &&;

 private:
  friend class SchemaCompiler;

  // Starts the session from an explicit root; the first entry starts it from
  // the root document's own root.
  void start(ValueView root);
  void ensure_started();
  [[nodiscard]] Result<SchemaId> adopt(SchemaId id);

  SchemaCompiler compiler_;
  std::unordered_map<std::uint64_t, SchemaId> entry_ids_;
  bool started_ = false;
  bool finished_ = false;
};

/** @brief Convenience wrapper around SchemaCompiler::compile(). */
[[nodiscard]] Result<CompiledSchema> compile_schema(const ParsedDocument& document, ValueView root,
                                                    const CompileOptions& options = CompileOptions());

}  // namespace oascpp::schema
