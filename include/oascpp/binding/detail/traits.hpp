/**
 * @file traits.hpp
 * @brief Type traits classifying supported binding container and variant types.
 */

#pragma once

#include <map>
#include <oascpp/binding/types.hpp>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

namespace oascpp::detail {

template <class T>
inline constexpr bool is_bound_optional = false;

template <class T>
inline constexpr bool is_bound_optional<std::optional<T>> = true;

template <class T>
inline constexpr bool is_bound_vector = false;

template <class T, class Allocator>
inline constexpr bool is_bound_vector<std::vector<T, Allocator>> = true;

template <class T>
inline constexpr bool is_bound_map = false;

template <class V, class Compare, class Allocator>
inline constexpr bool is_bound_map<std::map<std::string, V, Compare, Allocator>> = true;

template <class V, class Hash, class KeyEqual, class Allocator>
inline constexpr bool is_bound_map<std::unordered_map<std::string, V, Hash, KeyEqual, Allocator>> = true;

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
inline constexpr bool is_static_variant_case = false;

template <class Alt>
inline constexpr bool is_static_variant_case<StaticVariantCase<Alt>> = true;

// True when decoding an already-present value of type T may descend into child
// object fields that could consult `context.current_schema` (e.g. for `default`
// fallback). Scalar types (and containers of scalars) never inspect child schemas.
template <class T>
struct needs_child_schema_impl {
  static constexpr bool value =
      !(std::is_same_v<T, bool> || std::is_arithmetic_v<T> || std::is_same_v<T, std::string> || std::is_enum_v<T>);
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
