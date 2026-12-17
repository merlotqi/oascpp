/**
 * @file decode_helpers.hpp
 * @brief Shared decode context and integer/default helpers for both binding paths.
 *
 * Design notes
 * ------------
 * `DecodeContext` is the mutable state for one top-level `decode<T>()`
 * invocation. It is never shared across calls. Keeping it per-call allows both
 * binding implementations to be const, reentrant, and safe to reuse from a
 * shared `Bindings` object.
 *
 * The context carries four different concerns:
 *
 *   - a path stack (`tokens`) used to locate errors inside the input document;
 *   - accumulated `errors`, because decoding one object can fail in many fields;
 *   - an optional compiled schema and current `SchemaId`, used only for child
 *     schema lookup and schema `default` fallback;
 *   - decode options such as `apply_defaults`.
 *
 * The path stack stores lightweight tokens (`string_view` keys and array
 * indices), not owned JSON Pointer strings. It uses `SmallVector` with inline
 * capacity so ordinary nesting does not allocate. A full `ErrorPath` is built
 * only when `report()` is called on a failure path. This keeps the successful
 * decode path free of diagnostic allocations.
 *
 * `assign_integer()` is separate from JSON Schema validation. A schema may
 * allow a JSON number, but the C++ destination type may be narrower. This
 * helper performs the final representation check: integers must fit the target
 * type, and floating-point numbers are accepted only when they are finite,
 * integral, and representable. Failure is a binding-level `invalid_value`, not
 * a schema assertion failure.
 *
 * `lookup_schema_default()` is a thin forwarding helper. It exists so the
 * binding headers do not reach into compiled schema pools directly; all
 * default lookup goes through `schema::default_value()`.
 */

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <oascpp/binding/types.hpp>
#include <oascpp/detail/small_vector.hpp>
#include <oascpp/error.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/inspect.hpp>
#include <oascpp/value.hpp>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace oascpp::detail {

struct DecodeLocationToken {
  std::string_view key;
  std::size_t index = 0;
  bool is_index = false;
};

/**
 * @brief Per-decode diagnostics and schema context.
 * @note Path tokens use inline storage on the success path; ErrorPath is built only on failure.
 */
struct DecodeContext {
  // Path tokens are accumulated while descending into objects and arrays. They
  // stay as light views until an error is actually emitted.
  oascpp::detail::SmallVector<DecodeLocationToken, 32> tokens;

  // All failures from the current top-level decode land here. This allows one
  // object decode to report multiple independent field errors.
  ValidationResult errors;

  // The compiled schema is optional. Raw decode<T>(ValueView) leaves it null;
  // OpenAPI Target::decode supplies it so nested fields can find child schemas
  // and `default` annotations.
  const schema::CompiledSchema* schema = nullptr;

  // The schema node that corresponds to the value currently being decoded.
  // Container and member decoders temporarily replace it and restore it on the
  // way out.
  schema::SchemaId current_schema = schema::no_schema;

  // Additional schema nodes that also describe the current value. allOf branches
  // that both declare the same nested object contribute one schema each; the
  // primary `current_schema` plus this overlay are consulted together when
  // looking up properties, items and defaults.
  oascpp::detail::SmallVector<schema::SchemaId, 4> schema_overlay;

  // Per-call options, currently only whether schema defaults may be applied.
  DecodeOptions options;

  // Guards against stack exhaustion and self-referential schema defaults.
  // `depth` mirrors the recursive decode_core calls on the current path;
  // `active_defaults` records (schema, default value) pairs currently being
  // decoded so a default that expands back into itself reports a diagnostic
  // instead of recursing forever.
  static constexpr std::size_t max_decode_depth = 256;
  std::size_t depth = 0;
  struct ActiveDefault {
    schema::SchemaId schema = schema::no_schema;
    std::uint32_t value_index = 0;
  };
  oascpp::detail::SmallVector<ActiveDefault, 16> active_defaults;

  // Entering an object member or array element pushes one path token. The key
  // view usually points into the input arena, or into a static descriptor name,
  // so it remains valid for the duration of this decode call.
  void push_key(std::string_view key) { tokens.push_back({key, 0, false}); }
  void push_index(std::size_t index) { tokens.push_back({{}, index, true}); }

  // Leaving a member/element restores the parent path. Every recursive decoder
  // must balance its push/pop calls, including failure paths.
  void pop_back() noexcept {
    if (!tokens.empty()) {
      tokens.pop_back();
    }
  }

  [[nodiscard]] ErrorPath materialize_path() const {
    ErrorPath path;
    for (const DecodeLocationToken& t : tokens) {
      if (t.is_index) {
        path.push_index(t.index);
      } else {
        path.push_key(t.key);
      }
    }
    return path;
  }

  // Central diagnostic factory for both binding implementations. It converts
  // the current lightweight token stack into an owned ErrorPath, fills in the
  // observed type from the input, and appends to the accumulated result. This
  // is intentionally the only place that materializes binding paths; every
  // type branch returns the `false` value from this function directly.
  //
  // `code` is a std::error_code so custom categories from bind_custom() can be
  // preserved instead of being squeezed into a library-only enum.
  bool report(std::error_code code, std::string_view message, ValueView input, std::string_view expected = {}) {
    ValidationError error;
    error.code = code;
    error.instance_path = materialize_path();
    error.message = message;
    error.expected = expected;
    error.actual = input.valid() ? to_string(input.type()) : std::string_view("missing");
    ValidationResultAccess::add_error(errors, std::move(error));
    return false;
  }
};

// Final C++ representation check for integer destinations.
//
// JSON Schema may already have accepted a number, but C++ integer types are
// narrower. This helper rejects values that cannot be represented exactly.
// A real-valued NumberView is accepted only when it is finite, integral, and
// within the destination range. Integer NumberViews are checked without going
// through double, so uint64 values above int64_max remain exact.
template <class T>
bool assign_integer(NumberView number, T& output) {
  // Real path: no NaN/infinity, must be an integral value, and must fit after
  // conversion. `high_exclusive` avoids a rounded `max()+1` boundary.
  if (!number.is_integer) {
    const double value = number.as_real;
    const double low = static_cast<double>(std::numeric_limits<T>::lowest());
    const double high_exclusive = std::ldexp(1.0, std::numeric_limits<T>::digits);
    if (!(value >= low && value < high_exclusive && std::trunc(value) == value)) {
      return false;
    }
    output = static_cast<T>(value);
    return true;
  }
  // Unsigned path: compare in unsigned space so large uint64 values are not
  // truncated by a cast to int64 before the range check.
  if (number.is_unsigned) {
    if (number.as_unsigned > static_cast<std::uintmax_t>(std::numeric_limits<T>::max())) {
      return false;
    }
    output = static_cast<T>(number.as_unsigned);
    return true;
  }
  if constexpr (std::is_signed_v<T>) {
    if (number.as_signed < std::numeric_limits<T>::lowest() || number.as_signed > std::numeric_limits<T>::max()) {
      return false;
    }
  } else {
    if (number.as_signed < 0 || static_cast<std::uintmax_t>(number.as_signed) > std::numeric_limits<T>::max()) {
      return false;
    }
  }
  output = static_cast<T>(number.as_signed);
  return true;
}

// Default lookup is centralized here so binding headers never depend on
// internal SchemaNode layout. schema::default_value() follows $ref/$dynamicRef
// and allOf/anyOf/oneOf branches and returns an invalid ValueView when no
// default annotation is present.
inline ValueView lookup_schema_default(const schema::CompiledSchema& schema, schema::SchemaId id) noexcept {
  return schema::default_value(schema, id);
}

// Appends @p id to @p out when it is valid and not already present.
inline void add_unique_schema(oascpp::detail::SmallVector<schema::SchemaId, 8>& out,
                              schema::SchemaId id) noexcept {
  if (id == schema::no_schema) {
    return;
  }
  for (const schema::SchemaId existing : out) {
    if (existing == id) {
      return;
    }
  }
  out.push_back(id);
}

// Narrows the current schema scope to the unique oneOf/anyOf branch that
// validates @p input. Returns no_schema when the schema has no composition or
// the match is absent/ambiguous, in which case the caller keeps its scope.
inline schema::SchemaId narrow_variant_schema(const DecodeContext& context, ValueView input) {
  if (context.schema == nullptr || context.current_schema == schema::no_schema || !input.valid()) {
    return schema::no_schema;
  }
  const schema::CompositionBranchMatch match =
      schema::matching_composition_branch(*context.schema, context.current_schema, input);
  return match.schema;
}

// Looks up the schema default declared for the discriminator property, used
// when the instance omits a discriminator that has a schema-level default.
inline ValueView discriminator_default_value(const DecodeContext& context, std::string_view prop) {
  if (context.schema == nullptr || context.current_schema == schema::no_schema) {
    return ValueView();
  }
  schema::SchemaId direct = schema::no_schema;
  if (schema::try_direct_property_schema(*context.schema, context.current_schema, prop, direct)) {
    return direct == schema::no_schema ? ValueView() : lookup_schema_default(*context.schema, direct);
  }
  const std::vector<schema::SchemaId> candidates =
      schema::matching_property_schemas(*context.schema, context.current_schema, prop);
  for (const schema::SchemaId candidate : candidates) {
    const ValueView def = lookup_schema_default(*context.schema, candidate);
    if (def.valid()) {
      return def;
    }
  }
  return ValueView();
}

}  // namespace oascpp::detail
