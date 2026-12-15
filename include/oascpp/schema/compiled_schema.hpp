/**
 * @file compiled_schema.hpp
 * @brief Immutable compiled schema graph and read-only SchemaView facade.
 *
 * CompiledSchema owns shared references to all source documents and stores
 * compiled nodes in internal structure-of-arrays pools. Public callers inspect
 * compiled schemas via SchemaView and the functions in <oascpp/schema/inspect.hpp>.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <oascpp/schema/detail/graph.hpp>
#include <oascpp/schema/dialect.hpp>
#include <oascpp/value.hpp>
#include <string_view>
#include <vector>

namespace oascpp::regex::detail {
class CompiledTable;
}

namespace oascpp::schema {

class CompiledSchema;
class CompiledEcma262RegexTable;
struct TypeHint;

/** @brief Instance type bits; a node with types == 0 constrains nothing. */
enum TypeBit : std::uint8_t {
  type_bit_null = 1u << 0,
  type_bit_boolean = 1u << 1,
  type_bit_object = 1u << 2,
  type_bit_array = 1u << 3,
  type_bit_number = 1u << 4,
  type_bit_string = 1u << 5,
  type_bit_integer = 1u << 6,
};

/**
 * @brief Lightweight read-only facade over one node in a CompiledSchema.
 * @note Borrows from the CompiledSchema; valid only while that graph is alive.
 */
class SchemaView {
 public:
  SchemaView() noexcept = default;
  SchemaView(const CompiledSchema* schema, SchemaId id) noexcept : schema_(schema), id_(id) {}

  [[nodiscard]] bool valid() const noexcept;
  explicit operator bool() const noexcept { return valid(); }
  [[nodiscard]] SchemaId id() const noexcept { return id_; }

  /** @brief Dialect governing the resource this schema node belongs to. */
  [[nodiscard]] Dialect dialect() const noexcept;

  /** @brief JSON Pointer of this schema node inside its source document. */
  [[nodiscard]] std::string_view schema_path() const noexcept;

  /** @brief Static over-approximation of JSON types admitted by this schema. */
  [[nodiscard]] TypeHint types() const;

  /** @brief Subschema for object property @p name (invalid view if absent). */
  [[nodiscard]] SchemaView property(std::string_view name) const noexcept;

  /** @brief Subschema for array element at @p index (invalid view if absent). */
  [[nodiscard]] SchemaView item(std::size_t index) const noexcept;

  /** @brief Value of the `default` annotation (following $ref), or invalid view. */
  [[nodiscard]] ValueView default_value() const noexcept;

  /** @brief Value of the `title` annotation if string, else empty view. */
  [[nodiscard]] std::string_view title() const noexcept;

  /** @brief Value of the `description` annotation if string, else empty view. */
  [[nodiscard]] std::string_view description() const noexcept;

  /** @brief Captured annotation value for @p name on this node, or invalid view. */
  [[nodiscard]] ValueView keyword(std::string_view name) const noexcept;

  /** @brief Original JSON/YAML node this schema was compiled from, or invalid view. */
  [[nodiscard]] ValueView source() const noexcept;

 private:
  const CompiledSchema* schema_ = nullptr;
  SchemaId id_ = no_schema;
};

/**
 * @brief Immutable compiled schema graph with memoised nodes and shared pools.
 * @note Retains shared ownership of its root and external source documents.
 */
class CompiledSchema {
 public:
  CompiledSchema() = default;

  [[nodiscard]] bool valid() const noexcept { return !entries_.empty() || root_ != no_schema; }
  [[nodiscard]] SchemaId root() const noexcept { return root_; }
  [[nodiscard]] std::size_t size() const noexcept { return nodes_.size(); }

  // True when id names a compiled node of this graph. Handles outlive the
  // compiler, so a handle taken from a different graph is simply not contained.
  [[nodiscard]] bool contains(SchemaId id) const noexcept { return id != no_schema && id < nodes_.size(); }

  // Entry points the compiler exposed, in registration order. Out-of-range
  // indices return no_schema (noexcept).
  [[nodiscard]] std::size_t entry_count() const noexcept { return entries_.size(); }
  [[nodiscard]] SchemaId entry(std::size_t index) const noexcept {
    return index < entries_.size() ? entries_[index] : no_schema;
  }

  /** @brief Returns a read-only facade over node @p id (invalid if not contained). */
  [[nodiscard]] SchemaView view(SchemaId id) const noexcept {
    return contains(id) ? SchemaView(this, id) : SchemaView();
  }

  /** @brief Returns a read-only facade over the root entry node. */
  [[nodiscard]] SchemaView root_view() const noexcept { return view(root_); }

  // Dialect profile of the root entry's resource. Prefer resource_profile().
  [[nodiscard]] const DialectProfile& profile() const noexcept { return profile_; }

  // Invalid default-constructed schemas expose an empty document.
  [[nodiscard]] const ParsedDocument& document() const noexcept {
    static const ParsedDocument empty_document;
    return documents_.empty() || documents_.front() == nullptr ? empty_document : *documents_.front();
  }

  // Document a reference points into. Out-of-range refs fall back to an empty document.
  [[nodiscard]] const ParsedDocument& document_at(std::uint32_t doc_index) const noexcept {
    static const ParsedDocument empty_document;
    return doc_index < documents_.size() && documents_[doc_index] != nullptr ? *documents_[doc_index] : empty_document;
  }

  [[nodiscard]] std::size_t document_count() const noexcept { return documents_.size(); }
  [[nodiscard]] std::size_t resource_count() const noexcept { return resources_.size(); }

  [[nodiscard]] bool has_unevaluated_keywords() const noexcept { return has_unevaluated_keywords_; }
  [[nodiscard]] bool has_access_keywords() const noexcept { return has_access_keywords_; }

  /**
   * @brief Returns all unique regex patterns referenced by `pattern` and
   *        `patternProperties` across every node in this graph, sorted and deduplicated.
   * @note Returned views borrow from this graph's immutable text pool.
   */
  [[nodiscard]] std::vector<std::string_view> patterns() const;

  [[nodiscard]] std::uint16_t vocabularies() const noexcept { return vocabularies_; }
  [[nodiscard]] bool has_vocabulary(std::uint16_t bit) const noexcept { return (vocabularies_ & bit) != 0; }

  [[nodiscard]] const DialectProfile& resource_profile(ResourceId id) const noexcept {
    return id < resource_profiles_.size() ? resource_profiles_[id] : profile_;
  }

  [[nodiscard]] std::uint16_t resource_vocabularies(ResourceId id) const noexcept {
    return id < resources_.size() ? resources_[id].vocabularies : vocabularies_;
  }

  // Materialises a document location as a view. Zero-copy: the document is
  // owned by this graph, never copied.
  [[nodiscard]] ValueView value_view(const DocumentRef& ref) const noexcept {
    return ValueView(&document_at(ref.doc_index), ref.node_index);
  }

  // Captured annotation value of one keyword on one node; invalid view when absent.
  [[nodiscard]] ValueView keyword_value(SchemaId id, std::string_view keyword) const noexcept {
    if (!contains(id)) {
      return ValueView();
    }
    const detail::SchemaNode& node = nodes_[id];
    for (std::uint32_t index = 0; index < node.annotations.count; ++index) {
      const detail::AnnotationEntry& entry = annotation_at(node.annotations, index);
      if (text(entry.key_off, entry.key_len) == keyword) {
        return value_view(entry.value);
      }
    }
    return ValueView();
  }

 private:
  friend class SchemaCompiler;
  friend class SchemaCompileSession;
  friend class SchemaView;
  friend class CompiledEcma262RegexTable;
  friend class detail::ValidationRun;
  friend struct detail::GraphAccess;

  [[nodiscard]] std::shared_ptr<const regex::detail::CompiledTable> compiled_regex_table() const noexcept {
    return regex_table_;
  }

  [[nodiscard]] const detail::SchemaNode& node(SchemaId id) const noexcept { return nodes_[id]; }
  [[nodiscard]] const detail::SchemaResource& resource(ResourceId id) const noexcept { return resources_[id]; }

  [[nodiscard]] std::string_view resource_uri(const detail::SchemaResource& entry) const noexcept {
    return text(entry.uri_off, entry.uri_len);
  }

  [[nodiscard]] std::string_view text(std::uint32_t off, std::uint32_t len) const noexcept {
    return std::string_view(text_.data() + off, static_cast<std::size_t>(len));
  }

  [[nodiscard]] std::string_view schema_path(const detail::SchemaNode& node) const noexcept {
    return text(node.schema_path_off, node.schema_path_len);
  }

  [[nodiscard]] std::string_view key(const detail::MemberEntry& entry) const noexcept {
    return text(entry.key_off, entry.key_len);
  }

  [[nodiscard]] std::string_view name(const detail::NameEntry& entry) const noexcept {
    return text(entry.off, entry.len);
  }

  [[nodiscard]] SchemaId subschema_at(const detail::SchemaRun& run, std::uint32_t index) const noexcept {
    return subschemas_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const detail::MemberEntry& member_at(const detail::SchemaRun& run, std::uint32_t index) const noexcept {
    return members_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const detail::NameEntry& name_at(const detail::SchemaRun& run, std::uint32_t index) const noexcept {
    return names_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const detail::DependentEntry& dependent_at(const detail::SchemaRun& run,
                                                           std::uint32_t index) const noexcept {
    return dependents_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] const detail::AnnotationEntry& annotation_at(const detail::SchemaRun& run,
                                                             std::uint32_t index) const noexcept {
    return annotation_pool_[static_cast<std::size_t>(run.off) + index];
  }

  [[nodiscard]] ValueView value_at(const detail::SchemaRun& run, std::uint32_t index) const noexcept {
    return value_view(values_[static_cast<std::size_t>(run.off) + index]);
  }

  [[nodiscard]] ValueView const_value(const detail::SchemaNode& node) const noexcept {
    return value_view(node.const_value);
  }

  std::vector<std::shared_ptr<const ParsedDocument>> documents_;
  std::vector<SchemaId> entries_;
  SchemaId root_ = no_schema;
  DialectProfile profile_;
  std::vector<DialectProfile> resource_profiles_;

  std::vector<detail::SchemaNode> nodes_;
  std::vector<detail::SchemaResource> resources_;
  std::vector<SchemaId> subschemas_;
  std::vector<detail::MemberEntry> members_;
  std::vector<detail::NameEntry> names_;
  std::vector<detail::DependentEntry> dependents_;
  std::vector<detail::AnnotationEntry> annotation_pool_;
  std::vector<DocumentRef> values_;
  std::vector<char> text_;
  std::shared_ptr<const regex::detail::CompiledTable> regex_table_;
  bool has_unevaluated_keywords_ = false;
  bool has_access_keywords_ = false;
  std::uint16_t vocabularies_ = 0;
};

}  // namespace oascpp::schema
