#pragma once

// Compiled schema representation: structure-of-arrays, no per-schema allocation
// beyond the pools owned by CompiledSchema. The schema document itself is kept
// alive by the caller and referenced by pointer, so compiling never copies the
// JSON tree.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <oascpp/schema/dialect.hpp>
#include <oascpp/value.hpp>
#include <string_view>
#include <vector>

namespace oascpp::schema {

using SchemaId = std::uint32_t;

inline constexpr SchemaId no_schema = static_cast<SchemaId>(-1);

// One bit per keyword the interpreter understands. Keywords that only produce
// annotations are not tracked here yet.
enum class Keyword : std::uint8_t {
  type = 0,
  enum_values,
  const_value,
  multiple_of,
  maximum,
  exclusive_maximum,
  minimum,
  exclusive_minimum,
  max_length,
  min_length,
  pattern,
  format,
  max_items,
  min_items,
  unique_items,
  max_contains,
  min_contains,
  items,
  prefix_items,
  contains,
  unevaluated_items,
  max_properties,
  min_properties,
  required,
  dependent_required,
  dependent_schemas,
  properties,
  pattern_properties,
  additional_properties,
  property_names,
  unevaluated_properties,
  all_of,
  any_of,
  one_of,
  not_schema,
  if_schema,
  then_schema,
  else_schema,
  ref,
  dynamic_ref,
  count,
};

inline constexpr std::uint64_t keyword_bit(Keyword keyword) noexcept {
  return std::uint64_t{1} << static_cast<unsigned>(keyword);
}

[[nodiscard]] constexpr bool has_keyword(std::uint64_t mask, Keyword keyword) noexcept {
  return (mask & keyword_bit(keyword)) != 0;
}

// Instance type bits. A node with types == 0 constrains nothing.
enum TypeBit : std::uint8_t {
  type_bit_null = 1u << 0,
  type_bit_boolean = 1u << 1,
  type_bit_object = 1u << 2,
  type_bit_array = 1u << 3,
  type_bit_number = 1u << 4,
  type_bit_string = 1u << 5,
  type_bit_integer = 1u << 6,
};

// Per-node flags.
enum SchemaFlags : std::uint8_t {
  schema_flag_none = 0,
  // The boolean schema `false`: every instance is rejected.
  schema_flag_false = 1u << 0,
  // $dynamicRef whose target declares a matching $dynamicAnchor, so resolution
  // has to consult the runtime dynamic scope instead of jumping statically.
  schema_flag_dynamic_dispatch = 1u << 1,
};

// A slice into one of CompiledSchema's pools.
struct SchemaRun {
  std::uint32_t off = 0;
  std::uint32_t count = 0;
};

// Object member plus the schema that applies to its value.
struct MemberEntry {
  std::uint32_t key_off = 0;
  std::uint32_t key_len = 0;
  SchemaId schema = no_schema;
};

// Property name without a schema, used by `required` and `dependentRequired`.
struct NameEntry {
  std::uint32_t off = 0;
  std::uint32_t len = 0;
};

// One entry of `dependentRequired` (run of names) or `dependentSchemas` (run of
// one schema).
struct DependentEntry {
  std::uint32_t key_off = 0;
  std::uint32_t key_len = 0;
  SchemaRun run;
};

// A schema node may live in any document the compiler loaded, so every index
// into the source document carries its document as well.
struct DocumentRef {
  std::uint32_t doc_index = 0;
  std::uint32_t node_index = 0;

  friend bool operator==(const DocumentRef& lhs, const DocumentRef& rhs) noexcept {
    return lhs.doc_index == rhs.doc_index && lhs.node_index == rhs.node_index;
  }
  friend bool operator!=(const DocumentRef& lhs, const DocumentRef& rhs) noexcept { return !(lhs == rhs); }
};

using ResourceId = std::uint32_t;

inline constexpr ResourceId no_resource = static_cast<ResourceId>(-1);

// A schema resource: a schema object that establishes its own base URI through
// `$id`, or the document root when there is no `$id` at all.
struct SchemaResource {
  ResourceId id = 0;
  std::uint32_t doc_index = 0;
  std::uint32_t root_node_index = 0;
  std::uint32_t uri_off = 0;
  std::uint32_t uri_len = 0;
  // Dialect and active vocabulary set of this resource. Never auto_detect once
  // compilation succeeds.
  Dialect dialect = Dialect::draft2020_12;
  std::uint16_t vocabularies = 0;
  // Anchor name -> schema node, scoped to this resource.
  SchemaRun anchors;
  SchemaRun dynamic_anchors;
};

// One metadata or content keyword captured verbatim: the value stays a view into
// the schema document so annotation output costs nothing at compile time.
struct AnnotationEntry {
  std::uint32_t key_off = 0;
  std::uint32_t key_len = 0;
  DocumentRef value;
};

struct SchemaNode {
  std::uint64_t present = 0;
  std::uint8_t types = 0;
  std::uint8_t flags = 0;

  // Location of the schema object this node was compiled from.
  DocumentRef source;
  // Resource this node belongs to; its base URI resolves relative references.
  ResourceId resource_id = 0;
  std::uint32_t schema_path_off = 0;
  std::uint32_t schema_path_len = 0;

  SchemaId ref = no_schema;
  SchemaId dynamic_ref = no_schema;
  SchemaId not_schema = no_schema;
  SchemaId if_schema = no_schema;
  SchemaId then_schema = no_schema;
  SchemaId else_schema = no_schema;
  SchemaId items = no_schema;
  SchemaId contains = no_schema;
  SchemaId additional_properties = no_schema;
  SchemaId property_names = no_schema;
  SchemaId unevaluated_properties = no_schema;
  SchemaId unevaluated_items = no_schema;

  NumberView minimum;
  NumberView maximum;
  NumberView exclusive_minimum;
  NumberView exclusive_maximum;
  NumberView multiple_of;

  SchemaRun all_of;
  SchemaRun any_of;
  SchemaRun one_of;
  SchemaRun prefix_items;
  SchemaRun properties;
  SchemaRun pattern_properties;
  SchemaRun required;
  SchemaRun dependent_required;
  SchemaRun dependent_schemas;
  SchemaRun enum_values;

  DocumentRef const_value;
  std::uint64_t min_length = 0;
  std::uint64_t max_length = 0;
  std::uint64_t min_items = 0;
  std::uint64_t max_items = 0;
  std::uint64_t min_properties = 0;
  std::uint64_t max_properties = 0;
  std::uint64_t min_contains = 0;
  std::uint64_t max_contains = 0;

  std::uint32_t pattern_off = 0;
  std::uint32_t pattern_len = 0;
  std::uint32_t format_off = 0;
  std::uint32_t format_len = 0;
  std::uint32_t dynamic_anchor_off = 0;
  std::uint32_t dynamic_anchor_len = 0;

  // Metadata / content keywords carried as annotations.
  SchemaRun annotations;
};

// A compiled schema graph. It borrows the root document and owns any documents
// it had to load itself: every document must outlive both the schema and every
// validation run that uses it.
class CompiledSchema {
 public:
  CompiledSchema() = default;

  [[nodiscard]] bool valid() const noexcept { return !entries_.empty() || root_ != no_schema; }
  [[nodiscard]] SchemaId root() const noexcept { return root_; }
  [[nodiscard]] std::size_t size() const noexcept { return nodes_.size(); }

  // True when id names a compiled node of this graph. Handles outlive the
  // compiler, so a handle taken from a different graph is simply not contained.
  [[nodiscard]] bool contains(SchemaId id) const noexcept { return id != no_schema && id < nodes_.size(); }

  // Entry points the compiler exposed, in registration order.
  [[nodiscard]] std::size_t entry_count() const noexcept { return entries_.size(); }
  [[nodiscard]] SchemaId entry(std::size_t index) const { return entries_.at(index); }
  // Dialect profile of the root entry's resource. Prefer resource_profile().
  // Deprecated: kept so existing callers keep compiling.
  [[nodiscard]] const DialectProfile& profile() const noexcept { return profile_; }

  // Throws std::out_of_range when id is not part of this compiled graph.
  [[nodiscard]] const SchemaNode& node(SchemaId id) const { return nodes_.at(id); }

  // Invalid default-constructed schemas expose an empty document.
  [[nodiscard]] const ParsedDocument& document() const noexcept {
    static const ParsedDocument empty_document;
    return documents_.empty() || documents_.front() == nullptr ? empty_document : *documents_.front();
  }

  // Document a reference points into. Out-of-range refs fall back to document 0.
  [[nodiscard]] const ParsedDocument& document_at(std::uint32_t doc_index) const noexcept {
    static const ParsedDocument empty_document;
    return doc_index < documents_.size() && documents_[doc_index] != nullptr ? *documents_[doc_index] : empty_document;
  }

  [[nodiscard]] std::size_t document_count() const noexcept { return documents_.size(); }

  [[nodiscard]] std::size_t resource_count() const noexcept { return resources_.size(); }

  // True when any compiled node carries unevaluatedProperties / unevaluatedItems,
  // which forces annotation collection even in the flag output format.
  [[nodiscard]] bool has_unevaluated_keywords() const noexcept { return has_unevaluated_keywords_; }

  // True when any compiled node captures readOnly / writeOnly, which lets
  // ValidationOptions::access_mode enforce them without full annotation collection.
  [[nodiscard]] bool has_access_keywords() const noexcept { return has_access_keywords_; }

  // Active standard vocabularies, as declared by the dialect's meta-schema.
  [[nodiscard]] std::uint16_t vocabularies() const noexcept { return vocabularies_; }

  [[nodiscard]] bool has_vocabulary(std::uint16_t bit) const noexcept { return (vocabularies_ & bit) != 0; }

  // Throws std::out_of_range when id is not part of this compiled graph.
  [[nodiscard]] const SchemaResource& resource(ResourceId id) const { return resources_.at(id); }

  // Profile of one resource; ids outside the graph fall back to the root profile.
  [[nodiscard]] const DialectProfile& resource_profile(ResourceId id) const noexcept {
    return id < resource_profiles_.size() ? resource_profiles_[id] : profile_;
  }

  [[nodiscard]] std::uint16_t resource_vocabularies(ResourceId id) const noexcept {
    return id < resources_.size() ? resources_[id].vocabularies : vocabularies_;
  }

  [[nodiscard]] std::string_view resource_uri(const SchemaResource& entry) const noexcept {
    return text(entry.uri_off, entry.uri_len);
  }

  [[nodiscard]] std::string_view text(std::uint32_t off, std::uint32_t len) const noexcept {
    return std::string_view(text_.data() + off, static_cast<std::size_t>(len));
  }

  [[nodiscard]] std::string_view schema_path(const SchemaNode& node) const noexcept {
    return text(node.schema_path_off, node.schema_path_len);
  }

  [[nodiscard]] std::string_view key(const MemberEntry& entry) const noexcept {
    return text(entry.key_off, entry.key_len);
  }

  [[nodiscard]] std::string_view name(const NameEntry& entry) const noexcept { return text(entry.off, entry.len); }

  [[nodiscard]] SchemaId subschema_at(const SchemaRun& run, std::uint32_t index) const noexcept {
    return subschemas_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const MemberEntry& member_at(const SchemaRun& run, std::uint32_t index) const noexcept {
    return members_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const NameEntry& name_at(const SchemaRun& run, std::uint32_t index) const noexcept {
    return names_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const DependentEntry& dependent_at(const SchemaRun& run, std::uint32_t index) const noexcept {
    return dependents_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const AnnotationEntry& annotation_at(const SchemaRun& run, std::uint32_t index) const noexcept {
    return annotation_pool_[static_cast<std::size_t>(run.off) + index];
  }

  // Materialises a document location as a view. Zero-copy: the document is
  // borrowed, never copied.
  [[nodiscard]] ValueView value_view(const DocumentRef& ref) const noexcept {
    return ValueView(&document_at(ref.doc_index), ref.node_index);
  }

  // enum and const values are materialised views into their source document.
  [[nodiscard]] ValueView value_at(const SchemaRun& run, std::uint32_t index) const noexcept {
    return value_view(values_[static_cast<std::size_t>(run.off) + index]);
  }

  // Captured annotation value of one keyword on one node ("" if absent).
  [[nodiscard]] ValueView keyword_value(SchemaId id, std::string_view keyword) const noexcept {
    if (!contains(id)) {
      return ValueView();
    }
    const SchemaNode& node = nodes_[id];
    for (std::uint32_t index = 0; index < node.annotations.count; ++index) {
      const AnnotationEntry& entry = annotation_at(node.annotations, index);
      if (text(entry.key_off, entry.key_len) == keyword) {
        return value_view(entry.value);
      }
    }
    return ValueView();
  }

  [[nodiscard]] ValueView const_value(const SchemaNode& node) const noexcept { return value_view(node.const_value); }

 private:
  friend class SchemaCompiler;
  friend class SchemaCompileSession;

  // Index 0 is always the caller's root document, which stays borrowed.
  std::vector<const ParsedDocument*> documents_;
  // Documents fetched through a DocumentLoader, retained so the raw pointers in
  // documents_ never dangle after the compiler is destroyed.
  std::vector<std::shared_ptr<const ParsedDocument>> owned_external_documents_;
  // Entry points registered by the compiler. A single-entry compile holds just
  // the caller's root, so root_ == entries_.front().
  std::vector<SchemaId> entries_;
  SchemaId root_ = no_schema;
  DialectProfile profile_;
  std::vector<DialectProfile> resource_profiles_;

  std::vector<SchemaNode> nodes_;
  std::vector<SchemaResource> resources_;
  std::vector<SchemaId> subschemas_;
  std::vector<MemberEntry> members_;
  std::vector<NameEntry> names_;
  std::vector<DependentEntry> dependents_;
  std::vector<AnnotationEntry> annotation_pool_;
  std::vector<DocumentRef> values_;
  std::vector<char> text_;
  bool has_unevaluated_keywords_ = false;
  bool has_access_keywords_ = false;
  std::uint16_t vocabularies_ = 0;
};

}  // namespace oascpp::schema
