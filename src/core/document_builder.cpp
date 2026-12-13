/**
 * @file document_builder.cpp
 * @brief Two-phase arena construction: sibling lists while building, one flat
 *        child array once finish() runs.
 *
 * Adapters call make_*() to allocate nodes and append()/append_member() to link
 * them. Linking is O(1) through an intrusive sibling list; finish() then
 * flattens every list into a contiguous children_ array so ValueView can index
 * children in O(1) and iteration touches one cache line per level.
 *
 * This is the only place in the core that throws. A mis-built arena would not
 * fail at build time but would turn into out-of-bounds reads much later, so
 * validate_link() rejects bad links eagerly; the builder sits on the cold
 * adapter path, never on validation.
 */

#include <cassert>
#include <oascpp/document_builder.hpp>
#include <stdexcept>

namespace oascpp {

void DocumentBuilder::reserve(std::size_t node_count, std::size_t char_count) {
  nodes_.reserve(node_count);
  first_child_.reserve(node_count);
  last_child_.reserve(node_count);
  next_sibling_.reserve(node_count);
  parent_.reserve(node_count);
  chars_.reserve(char_count);
}

DocumentBuilder::NodeId DocumentBuilder::make_null() { return push(ValueType::null_value); }

// Booleans are stored in the same scalar word as numbers; as_boolean() reads it
// as != 0, so a boolean node never carries a numeric payload by accident.
DocumentBuilder::NodeId DocumentBuilder::make_boolean(bool value) {
  const NodeId id = push(ValueType::boolean);
  nodes_[id].scalar = value ? 1u : 0u;
  return id;
}

DocumentBuilder::NodeId DocumentBuilder::make_integer(std::int64_t value) {
  const NodeId id = push(ValueType::integer);
  nodes_[id].scalar = static_cast<std::uint64_t>(value);
  return id;
}

DocumentBuilder::NodeId DocumentBuilder::make_unsigned(std::uint64_t value) {
  const NodeId id = push(ValueType::integer);
  // The flag distinguishes values above int64_max, which must stay exact in
  // as_unsigned; as_signed is defined as 0 for those nodes.
  nodes_[id].flags |= detail::node_flag_unsigned;
  nodes_[id].scalar = value;
  return id;
}

DocumentBuilder::NodeId DocumentBuilder::make_real(double value) {
  const NodeId id = push(ValueType::real);
  nodes_[id].scalar = detail::encode_double(value);
  return id;
}

DocumentBuilder::NodeId DocumentBuilder::make_string(std::string_view value) {
  const NodeId id = push(ValueType::string);
  store_text(nodes_[id], value);
  return id;
}

DocumentBuilder::NodeId DocumentBuilder::make_array() { return push(ValueType::array); }

DocumentBuilder::NodeId DocumentBuilder::make_object() { return push(ValueType::object); }

Result<void> DocumentBuilder::try_append(NodeId parent, NodeId child) {
  Result<void> ok = check_link(parent, child, ValueType::array);
  if (!ok) {
    return ok;
  }
  link(parent, child);
  return {};
}

Result<void> DocumentBuilder::try_append_member(NodeId parent, std::string_view key, NodeId child) {
  Result<void> ok = check_link(parent, child, ValueType::object);
  if (!ok) {
    return ok;
  }
  const std::uint32_t key_off = static_cast<std::uint32_t>(chars_.size());
  const std::uint32_t key_len = static_cast<std::uint32_t>(key.size());
  chars_.insert(chars_.end(), key.begin(), key.end());
  detail::Node& target = nodes_[child];
  target.key_off = key_off;
  target.key_len = key_len;
  link(parent, child);
  return {};
}

void DocumentBuilder::append(NodeId parent, NodeId child) {
  // Order of children is creation order, which is why finish() can flatten the
  // sibling list without sorting: iteration order must match the source document
  // so that error paths and annotations read naturally.
  validate_link(parent, child, ValueType::array);
  link(parent, child);
}

void DocumentBuilder::append_member(NodeId parent, std::string_view key, NodeId child) {
  validate_link(parent, child, ValueType::object);
  // The member name lives on the child node, so iteration can yield key()
  // directly without a separate entry array.
  const std::uint32_t key_off = static_cast<std::uint32_t>(chars_.size());
  const std::uint32_t key_len = static_cast<std::uint32_t>(key.size());
  chars_.insert(chars_.end(), key.begin(), key.end());
  detail::Node& target = nodes_[child];
  target.key_off = key_off;
  target.key_len = key_len;
  link(parent, child);
}

std::size_t DocumentBuilder::size() const noexcept { return nodes_.size(); }

bool DocumentBuilder::empty() const noexcept { return nodes_.empty(); }

ParsedDocument DocumentBuilder::finish() {
  ParsedDocument doc;
  doc.nodes_ = std::move(nodes_);
  doc.chars_ = std::move(chars_);
  doc.children_.clear();
  doc.children_.reserve(doc.nodes_.size());

  // The build phase uses a linked sibling list; flatten it here into one
  // contiguous array so ValueView can index children in O(1).
  for (std::size_t id = 0; id < doc.nodes_.size(); ++id) {
    detail::Node& node = doc.nodes_[id];
    node.child_off = static_cast<std::uint32_t>(doc.children_.size());
    node.child_count = 0;
    for (NodeId child = first_child_[id]; child != invalid_node; child = next_sibling_[child]) {
      doc.children_.push_back(child);
      ++node.child_count;
    }
  }

  // Keep data() dereferenceable for empty strings and provide free terminators.
  doc.chars_.push_back('\0');
  nodes_.clear();
  chars_.clear();
  first_child_.clear();
  last_child_.clear();
  next_sibling_.clear();
  parent_.clear();
  return doc;
}

DocumentBuilder::NodeId DocumentBuilder::push(ValueType type) {
  assert(nodes_.size() < static_cast<std::size_t>(invalid_node));
  const NodeId id = static_cast<NodeId>(nodes_.size());
  detail::Node node;
  node.type = type;
  nodes_.push_back(node);
  first_child_.push_back(invalid_node);
  last_child_.push_back(invalid_node);
  next_sibling_.push_back(invalid_node);
  parent_.push_back(invalid_node);
  return id;
}

void DocumentBuilder::store_text(detail::Node& node, std::string_view text) {
  node.text_off = static_cast<std::uint32_t>(chars_.size());
  node.text_len = static_cast<std::uint32_t>(text.size());
  chars_.insert(chars_.end(), text.begin(), text.end());
}

Result<void> DocumentBuilder::check_link(NodeId parent, NodeId child, ValueType parent_type) const {
  if (parent >= nodes_.size() || child >= nodes_.size()) {
    return Error{CoreError::invalid_value, "DocumentBuilder node id is out of range"};
  }
  if (nodes_[parent].type != parent_type) {
    return Error{CoreError::invalid_type, "DocumentBuilder parent has the wrong container type"};
  }
  if (parent == child || parent_[child] != invalid_node) {
    return Error{CoreError::circular_reference, "DocumentBuilder nodes may be attached only once without cycles"};
  }
  for (NodeId ancestor = parent; ancestor != invalid_node; ancestor = parent_[ancestor]) {
    if (ancestor == child) {
      return Error{CoreError::circular_reference, "DocumentBuilder nodes may be attached only once without cycles"};
    }
  }
  return {};
}

void DocumentBuilder::validate_link(NodeId parent, NodeId child, ValueType parent_type) const {
  // A node may be attached once. The ancestor walk also rejects cycles that
  // would otherwise make the finished tree impossible to traverse.
  if (parent >= nodes_.size() || child >= nodes_.size()) {
    throw std::out_of_range("DocumentBuilder node id is out of range");
  }
  if (nodes_[parent].type != parent_type) {
    throw std::invalid_argument("DocumentBuilder parent has the wrong container type");
  }
  if (parent == child || parent_[child] != invalid_node) {
    throw std::logic_error("DocumentBuilder nodes may be attached only once without cycles");
  }
  for (NodeId ancestor = parent; ancestor != invalid_node; ancestor = parent_[ancestor]) {
    if (ancestor == child) {
      throw std::logic_error("DocumentBuilder nodes may be attached only once without cycles");
    }
  }
}

void DocumentBuilder::link(NodeId parent, NodeId child) {
  // Append in O(1) via the tail pointer; finish() later reorders siblings into
  // the flat children array in this same creation order.
  if (first_child_[parent] == invalid_node) {
    first_child_[parent] = child;
  } else {
    next_sibling_[last_child_[parent]] = child;
  }
  last_child_[parent] = child;
  parent_[child] = parent;
}

}  // namespace oascpp
