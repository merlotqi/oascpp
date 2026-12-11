#pragma once

// Schema compiler: turns a JSON Schema document into the flat, immutable graph
// described in compiled_schema.hpp.
//
// Design notes:
//   * every source schema node is compiled exactly once and memoised by its
//     arena index, so recursive $ref graphs terminate;
//   * $ref is resolved eagerly at compile time; unresolvable references are
//     compile errors rather than runtime surprises;
//   * the source document is borrowed by pointer and must outlive the result;
//   * pools are appended to in contiguous batches, so a SchemaRun never
//     interleaves with a nested compile.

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
};

class SchemaCompiler {
 public:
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

  // Fixes the dialect and vocabulary set of one resource, following the D3
  // rules: declared $schema, else inherit from the enclosing resource, else
  // CompileOptions::default_dialect, else CompileOptions::dialect.
  void resolve_resource_dialect(ResourceId id, ValueView resource_root, ResourceId enclosing_resource,
                                std::string_view uri);

  // Reads `$vocabulary` from the meta-schema at `uri` into out_vocabularies,
  // rejecting unknown vocabularies that are declared as required.
  [[nodiscard]] bool read_meta_schema_vocabularies(std::string_view uri, std::uint16_t& out_vocabularies);

  // Dialect profile of the resource currently being compiled.
  [[nodiscard]] const DialectProfile& active_profile() const noexcept {
    return schema_.resource_profile(active_resource_);
  }

  [[nodiscard]] bool vocabulary_active(std::uint16_t bit) const noexcept {
    return (schema_.resource_vocabularies(active_resource_) & bit) != 0;
  }

  // Walks the schema-valued keywords of one document, assigning every schema
  // object to a resource and recording `$id` / `$anchor` / `$dynamicAnchor`.
  void discover_resources(std::uint32_t doc_index, ValueView root, std::string_view base_uri);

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

  // --- reference resolution ----------------------------------------------

  [[nodiscard]] SchemaId resolve_reference(std::string_view ref, ResourceId current_resource);

  // Resolves a reference against a document base URI rather than a resource.
  [[nodiscard]] SchemaId resolve_reference_from_base(std::string_view ref, std::string_view base_uri);

  // Resolves a $dynamicRef. Sets out_dynamic_anchor when the target resource
  // declares a matching $dynamicAnchor, which makes the reference dispatch on
  // the runtime dynamic scope instead of resolving statically.
  [[nodiscard]] SchemaId resolve_dynamic_reference(std::string_view ref, ResourceId current_resource,
                                                   std::string& out_dynamic_anchor, bool& out_dispatch);

  [[nodiscard]] ValueView descend(ValueView container, const std::string& token);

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

  bool failed_ = false;
  ErrorCode error_code_ = ErrorCode::none;
  std::string error_message_;
  std::size_t depth_ = 0;
};

// Incremental compile session. Callers register extra documents and entry
// points one at a time; every entry shares one memoised graph, so a $ref that
// targets an already-registered entry reuses that exact node.
class SchemaCompileSession {
 public:
  explicit SchemaCompileSession(const ParsedDocument& root_document, CompileOptions options = CompileOptions());

  ~SchemaCompileSession() = default;
  SchemaCompileSession(SchemaCompileSession&&) noexcept = default;
  SchemaCompileSession& operator=(SchemaCompileSession&&) noexcept = default;
  SchemaCompileSession(const SchemaCompileSession&) = delete;
  SchemaCompileSession& operator=(const SchemaCompileSession&) = delete;

  // Registers a document under a URI and returns its document index.
  [[nodiscard]] Result<std::uint32_t> add_document(std::string_view uri,
                                                   std::shared_ptr<const ParsedDocument> document);

  // Compiles the schema at a location and registers it as an entry point.
  // Registering the same location twice returns the same SchemaId.
  [[nodiscard]] Result<SchemaId> add_entry(DocumentRef location, std::string_view base_uri = {});

  // Resolves a reference against a base URI and registers the target as an entry.
  [[nodiscard]] Result<SchemaId> add_entry_by_reference(std::string_view reference, std::string_view base_uri);

  // Finalizes the graph. The session must not be used afterwards.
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

// Convenience wrapper for the common case.
[[nodiscard]] Result<CompiledSchema> compile_schema(const ParsedDocument& document, ValueView root,
                                                    const CompileOptions& options = CompileOptions());

}  // namespace oascpp::schema
