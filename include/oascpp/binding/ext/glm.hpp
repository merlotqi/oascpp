/**
 * @file glm.hpp
 * @brief GLM value codecs for fixed-size vectors and matrices.
 *
 * Including this header enables compile-time decoding for `glm::vec` and
 * `glm::mat` objects in both `Bindings::decode<T>()` and `oascpp::decode<T>()`.
 * Vectors use flat JSON arrays. Matrices use row-major nested arrays where the
 * outer array has `Rows` entries and each row has `Cols` entries. GLM stores
 * matrix coefficients column-major, so the codec writes through `output[col][row]`
 * instead of assuming a memory layout. Note GLM's template argument order:
 * `glm::mat<Cols, Rows, Scalar>` is decoded from `Rows` nested rows of `Cols`
 * elements each.
 *
 * This header only contributes the value codec. Include it explicitly after
 * `<oascpp/binding.hpp>` or `<oascpp/binding/static_binding.hpp>`; those
 * headers do not include extension headers. Predefine `OASCPP_HAS_GLM` to 0 or
 * 1 to override dependency detection.
 */

#pragma once

// Callers may predefine OASCPP_HAS_GLM to 0 or 1 to override detection.
#if !defined(OASCPP_HAS_GLM)
#if defined(__has_include)
#if __has_include(<glm/glm.hpp>)
#define OASCPP_HAS_GLM 1
#else
#define OASCPP_HAS_GLM 0
#endif
#else
#define OASCPP_HAS_GLM 0
#endif
#endif

#if OASCPP_HAS_GLM

#include <cstddef>
#include <glm/glm.hpp>
#include <oascpp/binding/codec.hpp>
#include <oascpp/binding/detail/decode_core.hpp>
#include <type_traits>

namespace oascpp {

namespace detail {

template <glm::length_t L, class Scalar, glm::qualifier Q, class Target>
bool decode_glm_vector_coefficients(DecodeAccess<Target>& decoder, ValueView input, glm::vec<L, Scalar, Q>& output) {
  auto assign = [](const auto& values, auto& target) {
    for (std::size_t index = 0; index < values.size(); ++index) {
      target[static_cast<glm::length_t>(index)] = values[index];
    }
  };
  return decode_fixed_array<Scalar, static_cast<std::size_t>(L)>(decoder, input, output, assign);
}

template <glm::length_t Cols, glm::length_t Rows, class Scalar, glm::qualifier Q, class Target>
bool decode_glm_matrix_coefficients(DecodeAccess<Target>& decoder, ValueView input,
                                    glm::mat<Cols, Rows, Scalar, Q>& output) {
  auto assign = [](const auto& values, auto& target) {
    for (glm::length_t row = 0; row < Rows; ++row) {
      for (glm::length_t col = 0; col < Cols; ++col) {
        target[col][row] =
            values[static_cast<std::size_t>(row) * static_cast<std::size_t>(Cols) + static_cast<std::size_t>(col)];
      }
    }
  };
  return decode_fixed_matrix<Scalar, static_cast<std::size_t>(Rows), static_cast<std::size_t>(Cols)>(
      decoder, FixedMatrixEncoding::nested_rows, input, output, assign);
}

}  // namespace detail

template <glm::length_t L, class Scalar, glm::qualifier Q>
struct BindingValueCodec<glm::vec<L, Scalar, Q>,
                         std::enable_if_t<(L > 0 && std::is_arithmetic_v<Scalar> &&
                                           sizeof(glm::vec<L, Scalar, Q>) <= max_inline_binding_size)>> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, glm::vec<L, Scalar, Q>& output) {
    return detail::decode_glm_vector_coefficients<L, Scalar, Q>(decoder, input, output);
  }
};

template <glm::length_t Cols, glm::length_t Rows, class Scalar, glm::qualifier Q>
struct BindingValueCodec<glm::mat<Cols, Rows, Scalar, Q>,
                         std::enable_if_t<(Cols > 0 && Rows > 0 && std::is_arithmetic_v<Scalar> &&
                                           sizeof(glm::mat<Cols, Rows, Scalar, Q>) <= max_inline_binding_size)>> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, glm::mat<Cols, Rows, Scalar, Q>& output) {
    return detail::decode_glm_matrix_coefficients<Cols, Rows, Scalar, Q>(decoder, input, output);
  }
};

}  // namespace oascpp

#endif
