/**
 * @file inspect.cpp
 * @brief Static queries over a compiled graph, for bindings and code generation.
 *
 * type_hint() computes the set of instance types a schema can accept, as far as
 * the static graph determines it, by walking the static edges ($ref,
 * $dynamicRef's static target, allOf, anyOf, oneOf, if/then/else, enum, const)
 * and intersecting the result at every conjunction. It is an approximation in two
 * known ways: `not` is ignored, because it can only narrow at runtime, and a
 * $dynamicRef is followed to its static target, because the dynamic scope does not
 * exist at compile time. Ignoring `not` errs towards "possible"; the dynamic
 * target may err in either direction. A cycle contributes "any" and ends the walk.
 *
 * The member lookups (property_schemas / item_schemas) are conservative in the
 * other direction: they return every schema that could apply, so a caller never
 * misses a constraint. try_direct_* are the precise fast path, valid only when the
 * schema has no composition or pattern keywords in the way.
 */

#include <algorithm>
#include <memory>
#include <oascpp/detail/small_vector.hpp>
#include <oascpp/regex/detail/compiled_table.hpp>
#include <oascpp/regex/detail/matcher.hpp>
#include <oascpp/schema/inspect.hpp>
#include <oascpp/schema/validator.hpp>

namespace oascpp::schema {

namespace detail {

struct GraphAccess {
  static const SchemaNode& node(const CompiledSchema& s, SchemaId id) noexcept { return s.node(id); }
  static const SchemaResource& resource(const CompiledSchema& s, ResourceId id) noexcept { return s.resource(id); }
  static std::string_view schema_path(const CompiledSchema& s, const SchemaNode& n) noexcept {
    return s.schema_path(n);
  }
  static std::string_view key(const CompiledSchema& s, const MemberEntry& e) noexcept { return s.key(e); }
  static SchemaId subschema_at(const CompiledSchema& s, const SchemaRun& r, std::uint32_t i) noexcept {
    return s.subschema_at(r, i);
  }
  static const MemberEntry& member_at(const CompiledSchema& s, const SchemaRun& r, std::uint32_t i) noexcept {
    return s.member_at(r, i);
  }
  static ValueView value_at(const CompiledSchema& s, const SchemaRun& r, std::uint32_t i) noexcept {
    return s.value_at(r, i);
  }
  static ValueView const_value(const CompiledSchema& s, const SchemaNode& n) noexcept { return s.const_value(n); }
  static std::shared_ptr<const regex::detail::CompiledTable> compiled_regex_table(const CompiledSchema& s) noexcept {
    return s.compiled_regex_table();
  }
};

}  // namespace detail

namespace {

using detail::GraphAccess;
using detail::has_keyword;
using detail::Keyword;
using detail::MemberEntry;
using detail::schema_flag_false;
using detail::SchemaNode;
using detail::SchemaRun;

std::uint8_t intersect_types(std::uint8_t a, std::uint8_t b) noexcept {
  if (a == 0) {
    return b;
  }
  if (b == 0) {
    return a;
  }
  // `integer` is a subset of `number`: a branch admitting numbers admits
  // integers too, so widen the number side before intersecting.
  const std::uint8_t a_eff = (a & type_bit_number) != 0 ? static_cast<std::uint8_t>(a | type_bit_integer) : a;
  const std::uint8_t b_eff = (b & type_bit_number) != 0 ? static_cast<std::uint8_t>(b | type_bit_integer) : b;
  return static_cast<std::uint8_t>(a_eff & b_eff);
}

TypeHint make_hint(std::uint8_t types, bool never) noexcept {
  TypeHint hint;
  hint.never = never;
  if (never) {
    return hint;
  }
  hint.possible_types = types;
  hint.nullable = types != 0 && (types & type_bit_null) != 0;
  return hint;
}

TypeHint intersect_hints(const TypeHint& a, const TypeHint& b) noexcept {
  if (a.never || b.never) {
    return make_hint(0, true);
  }
  const std::uint8_t both = intersect_types(a.possible_types, b.possible_types);
  if (a.possible_types != 0 && b.possible_types != 0 && both == 0) {
    return make_hint(0, true);
  }
  return make_hint(both, false);
}

TypeHint union_hints(const TypeHint& a, const TypeHint& b) noexcept {
  if (a.never) {
    return b;
  }
  if (b.never) {
    return a;
  }
  if (a.possible_types == 0 || b.possible_types == 0) {
    return make_hint(0, false);
  }
  return make_hint(static_cast<std::uint8_t>(a.possible_types | b.possible_types), false);
}

std::uint8_t type_mask(const ValueView& value) noexcept {
  if (value.is_null()) {
    return type_bit_null;
  }
  if (value.is_boolean()) {
    return type_bit_boolean;
  }
  if (value.is_integer()) {
    return type_bit_integer;
  }
  if (value.is_number()) {
    return type_bit_number;
  }
  if (value.is_string()) {
    return type_bit_string;
  }
  if (value.is_array()) {
    return type_bit_array;
  }
  if (value.is_object()) {
    return type_bit_object;
  }
  return 0;
}

/**
 * Computes the type hint for one node by intersecting the constraints of every
 * static edge. `visiting_` is a path stack, not a global visited set: the same
 * schema may legitimately be reached twice on different branches, and only a
 * repeat on the current path is a cycle.
 */
class HintWalker {
 public:
  explicit HintWalker(const CompiledSchema& schema) : schema_(schema) {}

  TypeHint hint(SchemaId id) { return hint_impl(id); }

 private:
  TypeHint hint_impl(SchemaId id) {
    if (!schema_.contains(id)) {
      return make_hint(0, false);
    }
    if (std::find(visiting_.begin(), visiting_.end(), id) != visiting_.end()) {
      // A cycle contributes "any" and terminates the walk.
      return make_hint(0, false);
    }
    visiting_.push_back(id);
    const SchemaNode& node = GraphAccess::node(schema_, id);

    TypeHint result = make_hint(node.types, false);
    if ((node.flags & schema_flag_false) != 0) {
      result = make_hint(0, true);
    } else {
      if (node.ref != no_schema) {
        result = intersect_hints(result, hint_impl(node.ref));
      }
      if (node.dynamic_ref != no_schema) {
        // Dynamic scope is a runtime concept; the static fallback target is the
        // best a compile-time hint can do.
        result = intersect_hints(result, hint_impl(node.dynamic_ref));
      }
      for (std::uint32_t index = 0; index < node.all_of.count; ++index) {
        result = intersect_hints(result, hint_impl(GraphAccess::subschema_at(schema_, node.all_of, index)));
      }
      result = intersect_hints(result, union_run(node.any_of));
      result = intersect_hints(result, union_run(node.one_of));
      if (node.if_schema != no_schema) {
        // The absent branch counts as "any".
        const TypeHint then_hint = node.then_schema != no_schema ? hint_impl(node.then_schema) : make_hint(0, false);
        const TypeHint else_hint = node.else_schema != no_schema ? hint_impl(node.else_schema) : make_hint(0, false);
        result = intersect_hints(result, union_hints(then_hint, else_hint));
      }
      if (has_keyword(node.present, Keyword::enum_values)) {
        TypeHint branches = make_hint(0, true);
        for (std::uint32_t index = 0; index < node.enum_values.count; ++index) {
          branches = union_hints(branches,
                                 make_hint(type_mask(GraphAccess::value_at(schema_, node.enum_values, index)), false));
        }
        result = intersect_hints(result, branches);
      }
      if (has_keyword(node.present, Keyword::const_value)) {
        result = intersect_hints(result, make_hint(type_mask(GraphAccess::const_value(schema_, node)), false));
      }
      // `not` is ignored: it can only narrow at runtime.
    }

    visiting_.pop_back();
    return result;
  }

  TypeHint union_run(const SchemaRun& run) {
    if (run.count == 0) {
      return make_hint(0, false);  // absent keyword: no restriction
    }
    TypeHint branches = make_hint(0, true);
    for (std::uint32_t index = 0; index < run.count; ++index) {
      branches = union_hints(branches, hint_impl(GraphAccess::subschema_at(schema_, run, index)));
    }
    return branches;
  }

  const CompiledSchema& schema_;
  oascpp::detail::SmallVector<SchemaId, 32> visiting_;
};

/**
 * Conservative member walker: collects every schema that could apply to a name
 * (or an index), following $ref, allOf, anyOf and oneOf, and stopping at a
 * visited set so a recursive schema terminates.
 *
 * It cannot evaluate patterns, so every patternProperties entry is reported as
 * potentially applicable, and a name that is not in `properties` is reported
 * against additionalProperties as well: at runtime it might match no pattern and
 * fall through. Callers get a superset, never a subset.
 */
class MemberWalker {
 public:
  MemberWalker(const CompiledSchema& schema, std::vector<SchemaId>& out, std::string_view name, bool by_index,
               std::size_t index, bool filter_patterns)
      : schema_(schema),
        out_(out),
        name_(name),
        by_index_(by_index),
        index_(index),
        filter_patterns_(filter_patterns),
        regex_table_(GraphAccess::compiled_regex_table(schema)) {}

  void walk(SchemaId id) {
    if (!schema_.contains(id)) {
      return;
    }
    if (std::find(visited_.begin(), visited_.end(), id) != visited_.end()) {
      return;
    }
    visited_.push_back(id);
    const SchemaNode& node = GraphAccess::node(schema_, id);

    if (node.ref != no_schema) {
      walk(node.ref);
    }
    if (node.dynamic_ref != no_schema) {
      walk(node.dynamic_ref);
    }
    for (std::uint32_t at = 0; at < node.all_of.count; ++at) {
      walk(GraphAccess::subschema_at(schema_, node.all_of, at));
    }
    for (std::uint32_t at = 0; at < node.any_of.count; ++at) {
      walk(GraphAccess::subschema_at(schema_, node.any_of, at));
    }
    for (std::uint32_t at = 0; at < node.one_of.count; ++at) {
      walk(GraphAccess::subschema_at(schema_, node.one_of, at));
    }

    if (by_index_) {
      if (index_ < node.prefix_items.count) {
        add(GraphAccess::subschema_at(schema_, node.prefix_items, static_cast<std::uint32_t>(index_)));
      } else if (node.items != no_schema) {
        add(node.items);
      }
      return;
    }

    bool matched = false;
    for (std::uint32_t at = 0; at < node.properties.count; ++at) {
      const MemberEntry& member = GraphAccess::member_at(schema_, node.properties, at);
      if (GraphAccess::key(schema_, member) == name_) {
        add(member.schema);
        matched = true;
      }
    }
    if (!filter_patterns_) {
      // Without a caller-supplied matcher every patternProperties entry may
      // apply, and any name not declared in `properties` might still miss every
      // pattern at runtime and fall through to `additionalProperties`.
      for (std::uint32_t at = 0; at < node.pattern_properties.count; ++at) {
        add(GraphAccess::member_at(schema_, node.pattern_properties, at).schema);
      }
    } else {
      // Decode-time lookup: match patterns against the compiled table so a
      // non-matching pattern cannot contribute defaults or child schemas. A
      // pattern the table could not compile stays conservative: its schema is
      // included and the name is not considered covered.
      for (std::uint32_t at = 0; at < node.pattern_properties.count; ++at) {
        const MemberEntry& entry = GraphAccess::member_at(schema_, node.pattern_properties, at);
        const auto* program = regex_table_ ? regex_table_->program(entry.regex_id) : nullptr;
        if (program == nullptr) {
          add(entry.schema);
          continue;
        }
        if (regex::detail::regex_search(*program, name_)) {
          matched = true;
          add(entry.schema);
        }
      }
    }
    if (!matched && node.additional_properties != no_schema) {
      add(node.additional_properties);
    }
  }

 private:
  void add(SchemaId id) {
    if (id == no_schema) {
      return;
    }
    if (std::find(out_.begin(), out_.end(), id) == out_.end()) {
      out_.push_back(id);
    }
  }

  const CompiledSchema& schema_;
  std::vector<SchemaId>& out_;
  std::string_view name_;
  bool by_index_;
  std::size_t index_;
  oascpp::detail::SmallVector<SchemaId, 32> visited_;
  bool filter_patterns_ = false;
  std::shared_ptr<const regex::detail::CompiledTable> regex_table_;
};

}  // namespace

TypeHint type_hint(const CompiledSchema& schema, SchemaId id) {
  HintWalker walker(schema);
  return walker.hint(id);
}

std::vector<SchemaId> property_schemas(const CompiledSchema& schema, SchemaId id, std::string_view name) {
  std::vector<SchemaId> out;
  MemberWalker walker(schema, out, name, false, 0, false);
  walker.walk(id);
  return out;
}

std::vector<SchemaId> matching_property_schemas(const CompiledSchema& schema, SchemaId id, std::string_view name) {
  std::vector<SchemaId> out;
  MemberWalker walker(schema, out, name, false, 0, true);
  walker.walk(id);
  return out;
}

std::vector<SchemaId> item_schemas(const CompiledSchema& schema, SchemaId id, std::size_t index) {
  std::vector<SchemaId> out;
  MemberWalker walker(schema, out, std::string_view(), true, index, false);
  walker.walk(id);
  return out;
}

/**
 * Precise fast path: follows a chain of pure $refs and returns the one schema that
 * governs `name`, including a fall-through to additionalProperties.
 *
 * Returns false, meaning "ask property_schemas() instead", as soon as anything
 * imprecise is in the way: a dynamic ref, a composition, or patternProperties.
 * `out` is set to no_schema when the chain ends at a schema that declares no such
 * property and no additionalProperties, i.e. the member is unconstrained.
 *
 * The binary search below requires `properties` to be sorted, which the compiler
 * guarantees for maps with more than one entry (compile_member_map). That is the
 * only reason the small-map linear scan and the large-map search can coexist.
 */
bool try_direct_property_schema(const CompiledSchema& schema, SchemaId id, std::string_view name,
                                SchemaId& out) noexcept {
  // A $ref chain longer than this is treated as "not direct": the bound keeps a
  // pathological graph from turning inspection into an unbounded walk.
  constexpr std::size_t kMaxRefHops = 32;
  for (std::size_t hop = 0; hop < kMaxRefHops; ++hop) {
    if (!schema.contains(id)) {
      out = no_schema;
      return true;
    }
    const SchemaNode& node = GraphAccess::node(schema, id);
    if (node.dynamic_ref != no_schema || node.all_of.count != 0 || node.any_of.count != 0 || node.one_of.count != 0 ||
        node.pattern_properties.count != 0) {
      return false;
    }
    if (node.ref != no_schema) {
      if (node.properties.count != 0 || node.additional_properties != no_schema) {
        return false;
      }
      id = node.ref;
      continue;
    }
    const SchemaRun& props = node.properties;
    if (props.count <= 8) {
      for (std::uint32_t at = 0; at < props.count; ++at) {
        const MemberEntry& member = GraphAccess::member_at(schema, props, at);
        if (GraphAccess::key(schema, member) == name) {
          out = member.schema;
          return true;
        }
      }
    } else {
      std::uint32_t low = 0;
      std::uint32_t high = props.count;
      while (low < high) {
        const std::uint32_t mid = low + (high - low) / 2;
        const MemberEntry& member = GraphAccess::member_at(schema, props, mid);
        const std::string_view key = GraphAccess::key(schema, member);
        if (key == name) {
          out = member.schema;
          return true;
        }
        if (key < name) {
          low = mid + 1;
        } else {
          high = mid;
        }
      }
    }
    out = node.additional_properties;
    return true;
  }
  return false;
}

// Same contract as try_direct_property_schema, for positional lookup: prefixItems
// covers the first N positions and items covers the rest. Returns false when a
// composition or dynamic ref makes the answer ambiguous.
bool try_direct_item_schema(const CompiledSchema& schema, SchemaId id, std::size_t index, SchemaId& out) noexcept {
  constexpr std::size_t kMaxRefHops = 32;
  for (std::size_t hop = 0; hop < kMaxRefHops; ++hop) {
    if (!schema.contains(id)) {
      out = no_schema;
      return true;
    }
    const SchemaNode& node = GraphAccess::node(schema, id);
    if (node.dynamic_ref != no_schema || node.all_of.count != 0 || node.any_of.count != 0 || node.one_of.count != 0) {
      return false;
    }
    if (node.ref != no_schema) {
      if (node.prefix_items.count != 0 || node.items != no_schema) {
        return false;
      }
      id = node.ref;
      continue;
    }
    if (index < node.prefix_items.count) {
      out = GraphAccess::subschema_at(schema, node.prefix_items, static_cast<std::uint32_t>(index));
    } else {
      out = node.items;
    }
    return true;
  }
  return false;
}

ValueView default_value(const CompiledSchema& schema, SchemaId id) noexcept {
  // Breadth-first walk over static references and composition applicators: a
  // `default` annotation may sit on the schema itself, behind a $ref, or in an
  // allOf / anyOf / oneOf branch. The node's own default wins over anything it
  // points at, and branches are visited in declaration order. The walk uses
  // fixed storage and is capped so a cyclic or pathological graph cannot turn
  // an annotation lookup into an unbounded walk or an allocation.
  constexpr std::size_t kMaxPending = 128;
  constexpr std::size_t kMaxVisited = 64;
  SchemaId pending[kMaxPending];
  SchemaId visited[kMaxVisited];
  std::size_t pending_count = 0;
  std::size_t visited_count = 0;
  const auto enqueue = [&](SchemaId next) noexcept {
    if (next != no_schema && pending_count < kMaxPending) {
      pending[pending_count++] = next;
    }
  };
  enqueue(id);
  for (std::size_t head = 0; head < pending_count && visited_count < kMaxVisited; ++head) {
    const SchemaId current = pending[head];
    if (!schema.contains(current)) {
      continue;
    }
    bool seen = false;
    for (std::size_t index = 0; index < visited_count; ++index) {
      if (visited[index] == current) {
        seen = true;
        break;
      }
    }
    if (seen) {
      continue;
    }
    visited[visited_count++] = current;

    const ValueView def = schema.keyword_value(current, "default");
    if (def.valid()) {
      return def;
    }
    const SchemaNode& node = GraphAccess::node(schema, current);
    enqueue(node.ref);
    enqueue(node.dynamic_ref);
    for (std::uint32_t at = 0; at < node.all_of.count; ++at) {
      enqueue(GraphAccess::subschema_at(schema, node.all_of, at));
    }
    for (std::uint32_t at = 0; at < node.any_of.count; ++at) {
      enqueue(GraphAccess::subschema_at(schema, node.any_of, at));
    }
    for (std::uint32_t at = 0; at < node.one_of.count; ++at) {
      enqueue(GraphAccess::subschema_at(schema, node.one_of, at));
    }
  }
  return ValueView();
}

CompositionBranchMatch matching_composition_branch(const CompiledSchema& schema, SchemaId id, ValueView instance) {
  CompositionBranchMatch result;
  if (!instance.valid()) {
    return result;
  }
  constexpr std::size_t kMaxRefHops = 32;
  for (std::size_t hop = 0; hop < kMaxRefHops && schema.contains(id); ++hop) {
    const SchemaNode& node = GraphAccess::node(schema, id);
    const SchemaRun* run = nullptr;
    if (node.one_of.count != 0) {
      run = &node.one_of;
    } else if (node.any_of.count != 0) {
      run = &node.any_of;
    }
    if (run != nullptr) {
      result.branch_count = run->count;
      std::size_t matches = 0;
      for (std::uint32_t index = 0; index < run->count; ++index) {
        const SchemaId branch = GraphAccess::subschema_at(schema, *run, index);
        const ValidationResult verdict = validate(schema, branch, instance);
        if (verdict.ok()) {
          ++matches;
          result.schema = branch;
          result.index = index;
        }
      }
      if (matches != 1) {
        result.schema = no_schema;
      }
      return result;
    }
    if (node.ref == no_schema) {
      break;
    }
    id = node.ref;
  }
  return result;
}

bool SchemaView::valid() const noexcept { return schema_ != nullptr && schema_->contains(id_); }

Dialect SchemaView::dialect() const noexcept {
  if (!valid()) {
    return Dialect::draft2020_12;
  }
  const ResourceId res_id = GraphAccess::node(*schema_, id_).resource_id;
  if (res_id < schema_->resource_count()) {
    return GraphAccess::resource(*schema_, res_id).dialect;
  }
  return schema_->profile().dialect;
}

std::string_view SchemaView::schema_path() const noexcept {
  if (!valid()) {
    return {};
  }
  return GraphAccess::schema_path(*schema_, GraphAccess::node(*schema_, id_));
}

TypeHint SchemaView::types() const {
  if (!valid()) {
    return TypeHint{};
  }
  return type_hint(*schema_, id_);
}

SchemaView SchemaView::property(std::string_view name) const noexcept {
  if (!valid()) {
    return SchemaView();
  }
  SchemaId target = no_schema;
  if (try_direct_property_schema(*schema_, id_, name, target)) {
    return schema_->view(target);
  }
  const std::vector<SchemaId> candidates = property_schemas(*schema_, id_, name);
  return candidates.empty() ? SchemaView() : schema_->view(candidates.front());
}

SchemaView SchemaView::item(std::size_t index) const noexcept {
  if (!valid()) {
    return SchemaView();
  }
  SchemaId target = no_schema;
  if (try_direct_item_schema(*schema_, id_, index, target)) {
    return schema_->view(target);
  }
  const std::vector<SchemaId> candidates = item_schemas(*schema_, id_, index);
  return candidates.empty() ? SchemaView() : schema_->view(candidates.front());
}

ValueView SchemaView::default_value() const noexcept {
  if (!valid()) {
    return ValueView();
  }
  return schema::default_value(*schema_, id_);
}

std::string_view SchemaView::title() const noexcept {
  const ValueView v = keyword("title");
  return v.is_string() ? v.as_string() : std::string_view();
}

std::string_view SchemaView::description() const noexcept {
  const ValueView v = keyword("description");
  return v.is_string() ? v.as_string() : std::string_view();
}

ValueView SchemaView::keyword(std::string_view name) const noexcept {
  if (!valid()) {
    return ValueView();
  }
  return schema_->keyword_value(id_, name);
}

ValueView SchemaView::source() const noexcept {
  if (!valid()) {
    return ValueView();
  }
  return schema_->value_view(GraphAccess::node(*schema_, id_).source);
}

std::vector<std::string_view> CompiledSchema::patterns() const {
  std::vector<std::string_view> result;
  for (const detail::SchemaNode& current : nodes_) {
    if (has_keyword(current.present, Keyword::pattern)) {
      result.push_back(text(current.pattern_off, current.pattern_len));
    }
    if (has_keyword(current.present, Keyword::pattern_properties)) {
      for (std::uint32_t i = 0; i < current.pattern_properties.count; ++i) {
        result.push_back(key(member_at(current.pattern_properties, i)));
      }
    }
  }
  std::sort(result.begin(), result.end());
  result.erase(std::unique(result.begin(), result.end()), result.end());
  return result;
}

}  // namespace oascpp::schema
