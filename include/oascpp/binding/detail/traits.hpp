#pragma once

#include <map>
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

}  // namespace oascpp::detail
