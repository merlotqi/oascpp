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
 * @brief Like property_schemas(), but filters patternProperties by matching
 *        the compiled pattern against @p name.
 * @note Used by decoding, where a non-matching pattern must not contribute
 *       defaults or child schemas. Patterns the compiled table cannot evaluate
 *       stay conservative.
 */
[[nodiscard]] std::vector<SchemaId> matching_property_schemas(const CompiledSchema& schema, SchemaId id,
                                                              std::string_view name);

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

/** @brief Outcome of locating the one composition branch that accepts an instance. */
struct CompositionBranchMatch {
  /** @brief Branch schema id, or no_schema when no unique branch matched. */
  SchemaId schema = no_schema;
  /** @brief Position of the matching branch inside its oneOf/anyOf run. */
  std::uint32_t index = 0;
  /** @brief Number of branches in the composition run (0 when none). */
  std::uint32_t branch_count = 0;
};

/**
 * @brief Finds the unique oneOf/anyOf branch of @p id that validates @p instance.
 * @note Follows $ref chains. Returns schema == no_schema when @p id has no
 *       composition, no branch validates, or several branches validate.
 */
[[nodiscard]] CompositionBranchMatch matching_composition_branch(const CompiledSchema& schema, SchemaId id,
                                                                 ValueView instance);

}  // namespace oascpp::schema
