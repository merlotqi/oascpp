/**
 * @file inspect.hpp
 * @brief Static, side-effect-free introspection over a compiled schema graph.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <oascpp/schema/compiled_schema.hpp>
#include <string_view>
#include <vector>

namespace oascpp::schema {

/**
 * @brief Sound over-approximation of the types a schema can admit.
 * @note It may admit more than validation accepts, but never excludes a type
 *       that some valid instance could have. Dynamic scopes and `not` are not
 *       resolved here.
 */
struct TypeHint {
  /** @brief TypeBit mask; 0 means unknown or unconstrained. */
  std::uint8_t possible_types = 0;
  /** @brief Convenience flag: (possible_types & type_bit_null) != 0. */
  bool nullable = false;
  /** @brief True when the schema is unsatisfiable, e.g. boolean `false`. */
  bool never = false;
};

/** @brief Sound over-approximation of the types @p id can admit; no validation pass is run. */
[[nodiscard]] TypeHint type_hint(const CompiledSchema& schema, SchemaId id);

/**
 * @brief Candidate subschemas that apply to object member @p name.
 * @note Every returned id applies conjunctively; static $ref targets are followed,
 *       but runtime dynamic dispatch and `not` are not resolved.
 */
[[nodiscard]] std::vector<SchemaId> property_schemas(const CompiledSchema& schema, SchemaId id, std::string_view name);

[[nodiscard]] std::vector<SchemaId> item_schemas(const CompiledSchema& schema, SchemaId id, std::size_t index);

/**
 * @brief Allocation-free lookup for a direct property schema.
 * @return True when @p out fully answers the lookup (possibly no_schema);
 *         false when the caller must fall back to property_schemas().
 */
[[nodiscard]] bool try_direct_property_schema(const CompiledSchema& schema, SchemaId id, std::string_view name,
                                              SchemaId& out) noexcept;

[[nodiscard]] bool try_direct_item_schema(const CompiledSchema& schema, SchemaId id, std::size_t index,
                                          SchemaId& out) noexcept;

// Returns the `default` annotation value of @p id: the node's own default, or
// the first one reachable through $ref, $dynamicRef, allOf, anyOf, or oneOf in
// declaration order. Returns an invalid ValueView when none is declared. The
// walk is bounded and allocation-free.
[[nodiscard]] ValueView default_value(const CompiledSchema& schema, SchemaId id) noexcept;

}  // namespace oascpp::schema
