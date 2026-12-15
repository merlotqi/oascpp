/**
 * @file codec.hpp
 * @brief Declarative value-codec hooks shared by runtime and static bindings.
 *
 * A value codec maps one JSON value into a small C++ value type without going
 * through member-field reflection. It is intended for fixed-size mathematical
 * values such as Eigen matrices and GLM vectors. The decoder supplies a
 * recursive `decode<U>(ValueView, U&)` access object, so element conversion,
 * schema propagation, path tracking, and diagnostics stay in the binding core.
 *
 * Value codecs are restricted to small inline values. The constraints reject
 * standard owning containers and other types with non-trivial destruction.
 * They provide a structural guard, not a proof that an arbitrary user-defined
 * constructor never calls an allocator.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <oascpp/value.hpp>
#include <type_traits>

namespace oascpp {

/** @brief Largest target or element value accepted by the inline codec layer. */
inline constexpr std::size_t max_inline_binding_size = 256;

/** @brief Input representation used for fixed-size matrices. */
enum class FixedMatrixEncoding : std::uint8_t {
  nested_rows,
  flat_row_major,
  flat_column_major,
};

/**
 * @brief Compile-time codec customization point for one small stack value.
 *
 * Specializations set `enabled = true` and provide a function template:
 *
 * @code
 * template <class Decoder>
 * static bool decode(Decoder& decoder, ValueView input, T& output);
 * @endcode
 *
 * `Decoder::decode<U>()` recursively decodes one element through the binding
 * layer. `needs_child_schema` tells the schema-aware decoder whether child
 * schemas may affect a conversion. Numeric fixed-size values keep it false.
 *
 * A specialisation is only detected when `enabled` is true; leaving it out
 * silently falls back to the ordinary type handling. Custom decoders
 * (`BindingTraits<T>::decode()`, `bind_custom()`, `bind_inline_codec()`) are
 * consulted before `BindingValueCodec<T>`, so they take precedence when both
 * exist.
 */
template <class T, class Enable = void>
struct BindingValueCodec {
  static constexpr bool enabled = false;
  static constexpr bool needs_child_schema = false;
};

namespace detail {

template <class T, class = void>
struct has_binding_value_codec_impl : std::false_type {};

template <class T>
struct has_binding_value_codec_impl<T, std::enable_if_t<BindingValueCodec<T>::enabled>> : std::true_type {};

template <class T>
inline constexpr bool has_binding_value_codec = has_binding_value_codec_impl<T>::value;

template <class T, class = void>
struct codec_needs_child_schema_impl : std::false_type {};

template <class T>
struct codec_needs_child_schema_impl<T, std::void_t<decltype(BindingValueCodec<T>::needs_child_schema)>>
    : std::bool_constant<BindingValueCodec<T>::needs_child_schema> {};

template <class T>
inline constexpr bool codec_needs_child_schema = codec_needs_child_schema_impl<T>::value;

/**
 * @brief Structural stack-value guard for inline codecs and their elements.
 *
 * Trivial destruction excludes standard owning containers and other common
 * heap-backed values. The size bound keeps the target and any fixed inline
 * scratch array bounded.
 */
template <class T>
inline constexpr bool is_inline_binding_value =
    std::is_object_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_pointer_v<T> &&
    !std::is_reference_v<T> && !std::is_array_v<T> && std::is_default_constructible_v<T> &&
    std::is_move_assignable_v<T> && std::is_trivially_destructible_v<T> && sizeof(T) <= max_inline_binding_size;

}  // namespace detail

/**
 * @brief Decodes a fixed-length JSON array into stack storage and applies it to Output.
 *
 * The assignment callback has the form:
 *
 * @code
 * void(const std::array<Element, N>& values, Output& output);
 * @endcode
 *
 * The helper is available to `BindingValueCodec` specializations and runtime
 * registrations. The definitions are provided by `<oascpp/binding/bindings.hpp>`
 * and `<oascpp/binding/static_binding.hpp>` through their shared decode core.
 */
template <class Element, std::size_t N, class Decoder, class Output, class Assign>
[[nodiscard]] bool decode_fixed_array(Decoder& decoder, ValueView input, Output& output, Assign&& assign);

/**
 * @brief Decodes a fixed-size JSON matrix into stack storage and applies it to Output.
 *
 * The assignment callback receives coefficients in row-major order:
 *
 * @code
 * void(const std::array<Element, Rows * Cols>& values, Output& output);
 * @endcode
 */
template <class Element, std::size_t Rows, std::size_t Cols, class Decoder, class Output, class Assign>
[[nodiscard]] bool decode_fixed_matrix(Decoder& decoder, FixedMatrixEncoding encoding, ValueView input, Output& output,
                                       Assign&& assign);

}  // namespace oascpp
