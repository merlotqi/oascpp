/**
 * @file compiler_impl.hpp
 * @brief Internal SchemaCompiler and SchemaCompileSession pimpl definitions.
 *
 * Kept private under src/schema/detail/ so changes to compiler passes or
 * internal bookkeeping never break public headers or force downstream rebuilds.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <oascpp/schema/compiler.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace oascpp::schema {

using detail::AnnotationEntry;
using detail::DependentEntry;
using detail::has_keyword;
using detail::Keyword;
using detail::keyword_bit;
using detail::MemberEntry;
using detail::NameEntry;
using detail::schema_flag_dynamic_dispatch;
using detail::schema_flag_false;
using detail::schema_flag_none;
using detail::SchemaFlags;
using detail::SchemaNode;
using detail::SchemaResource;
using detail::SchemaRun;

namespace detail {
struct SessionImpl;
}  // namespace detail

class SchemaCompiler {
 public:
  [[nodiscard]] static Result<CompiledSchema> compile(std::shared_ptr<const ParsedDocument> document, ValueView root,
                                                      const CompileOptions& options = CompileOptions());

 private:
  friend class SchemaCompileSession;
  friend struct detail::SessionImpl;

  SchemaCompiler(std::shared_ptr<const ParsedDocument> document, const CompileOptions& options);

  // --- driver -------------------------------------------------------------

  void build_source_locations(std::uint32_t doc_index, ValueView root);
  [[nodiscard]] std::string source_path(std::uint32_t doc_index, std::uint32_t source) const;
  [[nodiscard]] SchemaId compile_schema(ValueView view);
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
  void read_metadata(SchemaNode& node, ValueView view);

  // --- schema resources ---------------------------------------------------

  void resolve_resource_dialect(ResourceId id, ValueView resource_root, ResourceId enclosing_resource,
                                std::string_view uri);
  [[nodiscard]] bool read_meta_schema_vocabularies(ResourceId id, std::string_view uri,
                                                   std::uint16_t& out_vocabularies);
  void activate_extension_vocabulary(ResourceId id, std::size_t index);

  [[nodiscard]] const DialectProfile& active_profile() const noexcept {
    return schema_.resource_profile(active_resource_);
  }

  [[nodiscard]] bool vocabulary_active(std::uint16_t bit) const noexcept {
    return (schema_.resource_vocabularies(active_resource_) & bit) != 0;
  }

  void discover_resources(std::uint32_t doc_index, ValueView subtree_root, std::string_view base_uri,
                          ResourceId enclosing_resource);
  [[nodiscard]] bool resource_assigned(std::uint32_t doc_index, std::uint32_t node_index) const;
  void register_document(std::uint32_t doc_index, std::string_view uri);
  [[nodiscard]] ResourceId add_resource(std::uint32_t doc_index, std::uint32_t root_node_index, std::string uri);
  [[nodiscard]] ResourceId resource_for(std::uint32_t doc_index, std::uint32_t node_index) const;
  [[nodiscard]] std::string_view resource_base(ResourceId id) const;
  [[nodiscard]] ResourceId load_document(const std::string& canonical_uri);
  [[nodiscard]] bool find_anchor(ResourceId resource, std::string_view name, DocumentRef& out_target) const;
  [[nodiscard]] bool find_dynamic_anchor(ResourceId resource, std::string_view name, DocumentRef& out_target) const;
  void finalize_resources();
  void resolve_pending_references();

  // --- reference resolution ----------------------------------------------

  [[nodiscard]] SchemaId resolve_reference(std::string_view ref, ResourceId current_resource, bool dynamic = false);
  [[nodiscard]] SchemaId resolve_reference_from_base(std::string_view ref, std::string_view base_uri);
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
  void fail(std::error_code code, std::string message);

  struct SourceLocation {
    std::uint32_t parent = no_schema;
    std::uint32_t position = 0;
  };

  struct PendingAnchor {
    ResourceId resource = 0;
    std::string name;
    DocumentRef target;
  };

  struct PendingRef {
    SchemaId owner_node = no_schema;
    ResourceId from_resource = 0;
    std::string ref;
    bool is_dynamic = false;
  };

  std::shared_ptr<const ParsedDocument> root_document_;
  CompileOptions options_;
  CompiledSchema schema_;

  std::uint32_t active_doc_ = 0;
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
  std::vector<ExtensionVocabulary> all_extension_vocabularies_;
  std::vector<std::vector<std::size_t>> resource_ext_vocabs_;

  SchemaId filling_node_ = no_schema;
  bool defer_unresolved_refs_ = true;

  bool failed_ = false;
  std::error_code error_code_;
  std::string error_message_;
  std::size_t depth_ = 0;
};

namespace detail {

struct SessionImpl {
  SessionImpl(std::shared_ptr<const ParsedDocument> root_document, const CompileOptions& options)
      : compiler(std::move(root_document), options) {}

  SchemaCompiler compiler;
  std::unordered_map<std::uint64_t, SchemaId> entry_ids;
  bool started = false;
  bool finished = false;
};

}  // namespace detail

}  // namespace oascpp::schema
