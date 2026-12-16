/**
 * @file traits.hpp
 * @brief Type traits classifying supported binding container and variant types.
 *
 * Design notes
 * ------------
 * The binding decoder is a type-driven recursive visitor. It does not use
 * inheritance, virtual functions, or a runtime "type kind" enum. Instead, each
 * supported C++ category is recognized by a `constexpr` trait, and the decoder
 * uses `if constexpr` to select the matching branch at compile time. Only the
 * selected branch survives into the generated code.
 *
 * These traits serve three purposes:
 *
 *   1. Shape classification: optional, vector, map, variant, and enum cases
 *      are recognized structurally from the target type `T`.
 *   2. Descriptor classification: `variant_case` and `variant_default` are
 *      checked against the descriptor types declared in `types.hpp`.
 *   3. Work avoidance: `needs_child_schema<T>` tells the decoder whether a
 *      value of type `T` can ever consult a compiled child schema. Primitive
 *      and enum types cannot, and neither can containers of primitives. This
 *      prevents schema lookups on the most common fields.
 *
 * The trait set intentionally recognizes only the supported standard-library
 * shapes. Unsupported types are rejected with `static_assert` in the decoder
 * rather than silently treated as structs.
 */

#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <oascpp/binding/codec.hpp>
#include <oascpp/binding/types.hpp>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

namespace oascpp::detail {

// The primary templates default to false. Specializations recognize the exact
// standard-library shapes supported by the binding layer. Unsupported types
// are not forced into a fallback category; the decoder rejects them instead.
template <class T>
inline constexpr bool is_bound_optional = false;

// std::optional is decoded as "missing/null -> reset, otherwise decode inner".
template <class T>
inline constexpr bool is_bound_optional<std::optional<T>> = true;

// Vectors are decoded element-by-element from JSON arrays. The allocator is
// part of the recognized shape so custom allocators remain supported.
template <class T>
inline constexpr bool is_bound_vector = false;

template <class T, class Allocator>
inline constexpr bool is_bound_vector<std::vector<T, Allocator>> = true;

// Maps are decoded from JSON objects. Keys must be std::string; the library
// does not invent conversions to arbitrary key types.
template <class T>
inline constexpr bool is_bound_map = false;

template <class V, class Compare, class Allocator>
inline constexpr bool is_bound_map<std::map<std::string, V, Compare, Allocator>> = true;

template <class V, class Hash, class KeyEqual, class Allocator>
inline constexpr bool is_bound_map<std::unordered_map<std::string, V, Hash, KeyEqual, Allocator>> = true;

// std::variant is supported in two modes: a registered discriminator table, or
// unregistered oneOf semantics that try each alternative.
template <class T>
inline constexpr bool is_bound_variant = false;

template <class... Ts>
inline constexpr bool is_bound_variant<std::variant<Ts...>> = true;

template <class Alt, class Variant>
inline constexpr bool is_variant_alternative = false;

template <class Alt, class... Ts>
inline constexpr bool is_variant_alternative<Alt, std::variant<Ts...>> = (std::is_same_v<Alt, Ts> || ...);

template <class T>
inline constexpr bool is_variant_case = false;

template <class Alt>
inline constexpr bool is_variant_case<VariantCase<Alt>> = true;

template <class T>
inline constexpr bool is_variant_default = false;

template <class Alt>
inline constexpr bool is_variant_default<VariantDefault<Alt>> = true;

template <class T>
inline constexpr bool is_static_variant_case = is_variant_case<T>;

// Standard-library value types decoded directly by both binding implementations.
template <class T>
inline constexpr bool is_bound_filesystem_path = std::is_same_v<T, std::filesystem::path>;

template <class T>
inline constexpr bool is_bound_chrono_duration = false;

template <class Rep, class Period>
inline constexpr bool is_bound_chrono_duration<std::chrono::duration<Rep, Period>> = true;

template <class T>
inline constexpr bool is_bound_system_time_point = std::is_same_v<T, std::chrono::system_clock::time_point>;

// True when decoding an already-present value of type T may descend into child
// object fields that could consult `context.current_schema` (e.g. for `default`
// fallback). Scalar types (and containers of scalars) never inspect child schemas.
//
// This trait is an optimization, not a correctness requirement. Without it the
// decoder would still work, but every primitive field would attempt a schema
// lookup that can never contribute anything. The recursion below propagates the
// answer through optional/vector/map so that `vector<string>` and
// `optional<int>` are also treated as schema-free leaves.
template <class T>
struct needs_child_schema_impl {
  static constexpr bool value =
      has_binding_value_codec<T>
          ? codec_needs_child_schema<T>
          : !(std::is_same_v<T, bool> || std::is_arithmetic_v<T> || std::is_same_v<T, std::string> ||
              std::is_enum_v<T> || is_bound_filesystem_path<T> || is_bound_chrono_duration<T> ||
              is_bound_system_time_point<T>);
};

template <class T>
struct needs_child_schema_impl<std::optional<T>> : needs_child_schema_impl<T> {};

template <class T, class Allocator>
struct needs_child_schema_impl<std::vector<T, Allocator>> : needs_child_schema_impl<T> {};

template <class V, class Compare, class Allocator>
struct needs_child_schema_impl<std::map<std::string, V, Compare, Allocator>> : needs_child_schema_impl<V> {};

template <class V, class Hash, class KeyEqual, class Allocator>
struct needs_child_schema_impl<std::unordered_map<std::string, V, Hash, KeyEqual, Allocator>>
    : needs_child_schema_impl<V> {};

template <class T>
inline constexpr bool needs_child_schema = needs_child_schema_impl<T>::value;

}  // namespace oascpp::detail
