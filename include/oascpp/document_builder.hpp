/**
 * @file document_builder.hpp
 * @brief Builder for the arena owned by ParsedDocument.
 *
 * JSON and YAML adapters translate their backend DOM through this API, and
 * tests construct documents directly with it.
 *
 * Usage contract:
 * - the first node created becomes the document root;
 * - later nodes may be created in any order, so a child's subtree can be built
 *   before the child is attached to its parent (the root must still be created
 *   first);
 * - every node may be attached at most once;
 * - finish() consumes the builder.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <oascpp/result.hpp>
#include <oascpp/value.hpp>
#include <string_view>
#include <vector>

namespace oascpp {

/**
 * @brief Builds a ParsedDocument by allocating arena nodes and linking them into a tree.
 * @note Non-copyable; move construction and move assignment are supported.
 */
class DocumentBuilder {
 public:
  using NodeId = std::uint32_t;

  static constexpr NodeId invalid_node = static_cast<NodeId>(-1);

  DocumentBuilder() = default;

  DocumentBuilder(const DocumentBuilder&) = delete;
  DocumentBuilder& operator=(const DocumentBuilder&) = delete;
  DocumentBuilder(DocumentBuilder&&) = default;
  DocumentBuilder& operator=(DocumentBuilder&&) = default;

  /**
   * @brief Pre-allocates storage for upcoming nodes and string bytes.
   * @param node_count Expected number of arena nodes.
   * @param char_count Expected number of bytes for strings and member names.
   */
  void reserve(std::size_t node_count, std::size_t char_count = 0);

  [[nodiscard]] NodeId make_null();
  [[nodiscard]] NodeId make_boolean(bool value);
  [[nodiscard]] NodeId make_integer(std::int64_t value);
  [[nodiscard]] NodeId make_unsigned(std::uint64_t value);
  [[nodiscard]] NodeId make_real(double value);
  [[nodiscard]] NodeId make_string(std::string_view value);
  [[nodiscard]] NodeId make_array();
  [[nodiscard]] NodeId make_object();

  /**
   * @brief Non-throwing variant of append(); returns an Error instead of throwing.
   */
  [[nodiscard]] Result<void> try_append(NodeId parent, NodeId child);

  /**
   * @brief Non-throwing variant of append_member(); returns an Error instead of throwing.
   */
  [[nodiscard]] Result<void> try_append_member(NodeId parent, std::string_view key, NodeId child);

  /**
   * @brief Appends @p child to array @p parent, preserving creation order.
   * @param parent Handle of an array node.
   * @param child Handle of a node not yet attached anywhere.
   * @note Throws for invalid IDs, a non-array parent, reattaching a node, or a cycle.
   *       In `-fno-exceptions` builds these invalid links abort instead; use
   *       try_append() for recoverable errors.
   */
  void append(NodeId parent, NodeId child);

  /**
   * @brief Appends @p child to object @p parent under @p key.
   * @param parent Handle of an object node.
   * @param key Member name; empty names are legal JSON.
   * @param child Handle of a node not yet attached anywhere.
   * @note Throws for invalid IDs, a non-object parent, reattaching a node, or a cycle.
   *       In `-fno-exceptions` builds these invalid links abort instead; use
   *       try_append_member() for recoverable errors.
   */
  void append_member(NodeId parent, std::string_view key, NodeId child);

  [[nodiscard]] std::size_t size() const noexcept;
  [[nodiscard]] bool empty() const noexcept;

  /**
   * @brief Consumes the builder and returns the document.
   * @note The builder must not be used afterwards; the root is the first node created.
   */
  ParsedDocument finish();

 private:
  [[nodiscard]] NodeId push(ValueType type);
  void store_text(detail::Node& node, std::string_view text);
  [[nodiscard]] Result<void> check_link(NodeId parent, NodeId child, ValueType parent_type) const;
  void validate_link(NodeId parent, NodeId child, ValueType parent_type) const;
  void link(NodeId parent, NodeId child);

  std::vector<detail::Node> nodes_;
  std::vector<char> chars_;
  std::vector<NodeId> first_child_;
  std::vector<NodeId> last_child_;
  std::vector<NodeId> next_sibling_;
  std::vector<NodeId> parent_;
};

}  // namespace oascpp
