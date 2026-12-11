#pragma once

#include <cstddef>
#include <cstdint>
#include <oascpp/schema/compiled_schema.hpp>
#include <string_view>
#include <vector>

namespace oascpp::schema {

// Static, side-effect-free view of the types a schema can admit. The result is a
// sound over-approximation: it may admit more than validation accepts, but never
// excludes a type some valid instance could have.
struct TypeHint {
  std::uint8_t possible_types = 0;  // TypeBit mask; 0 means "unknown / any"
  bool nullable = false;            // convenience: (possible_types & type_bit_null) != 0
  bool never = false;               // schema is unsatisfiable (e.g. boolean `false`)
};

[[nodiscard]] TypeHint type_hint(const CompiledSchema& schema, SchemaId id);

// Candidate subschemas that apply to a member value / array element. Each
// SchemaId in the result applies (conjunctively) by the static rules below.
[[nodiscard]] std::vector<SchemaId> property_schemas(const CompiledSchema& schema, SchemaId id, std::string_view name);

[[nodiscard]] std::vector<SchemaId> item_schemas(const CompiledSchema& schema, SchemaId id, std::size_t index);

// Zero-allocation fast paths for direct (non-composed) schemas. Return true
// when the lookup is completely resolved into `out` (which may be `no_schema`);
// return false if the caller must fall back to `property_schemas` / `item_schemas`.
[[nodiscard]] bool try_direct_property_schema(const CompiledSchema& schema, SchemaId id, std::string_view name,
                                              SchemaId& out) noexcept;

[[nodiscard]] bool try_direct_item_schema(const CompiledSchema& schema, SchemaId id, std::size_t index,
                                          SchemaId& out) noexcept;

}  // namespace oascpp::schema
