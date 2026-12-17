/**
 * @file eigen.hpp
 * @brief Eigen value codecs for fixed-size Matrix and Array types.
 *
 * Including this header enables compile-time decoding for fixed-size dense
 * Eigen objects in both `Bindings::decode<T>()` and `oascpp::decode<T>()`.
 * Types with a compile-time row or column count of one use flat JSON arrays;
 * all other fixed matrices and arrays use row-major nested arrays by default. A
 * runtime `bind_fixed_matrix` registration can override the matrix layout per
 * Binding registry.
 *
 * Dynamic-size Eigen types, sparse types, Map/Ref views, and expression
 * templates are deliberately excluded because they do not describe a small
 * inline destination value.
 *
 * This header only contributes the value codec. Include it explicitly after
 * `<oascpp/binding.hpp>` or `<oascpp/binding/static_binding.hpp>`; those
 * headers do not include extension headers. Predefine `OASCPP_HAS_EIGEN` to 0
 * or 1 to override dependency detection.
 */

#pragma once

// Callers may predefine OASCPP_HAS_EIGEN to 0 or 1 to override detection.
#if !defined(OASCPP_HAS_EIGEN)
#if defined(__has_include)
#if __has_include(<Eigen/Core>)
#define OASCPP_HAS_EIGEN 1
#else
#define OASCPP_HAS_EIGEN 0
#endif
#else
#define OASCPP_HAS_EIGEN 0
#endif
#endif

#if OASCPP_HAS_EIGEN

#include <Eigen/Core>
#include <cstddef>
#include <oascpp/binding/codec.hpp>
#include <oascpp/binding/detail/decode_core.hpp>
#include <type_traits>

namespace oascpp {

namespace detail {

template <class Scalar, int Rows, int Cols, int Options, int MaxRows, int MaxCols, class Target>
bool decode_eigen_coefficients(DecodeAccess<Target>& decoder, ValueView input,
                               Eigen::Matrix<Scalar, Rows, Cols, Options, MaxRows, MaxCols>& output) {
  auto assign = [](const auto& values, auto& target) {
    for (int row = 0; row < Rows; ++row) {
      for (int col = 0; col < Cols; ++col) {
        target(row, col) = values[static_cast<std::size_t>(row * Cols + col)];
      }
    }
  };
  if constexpr (Rows == 1 || Cols == 1) {
    return decode_fixed_array<Scalar, static_cast<std::size_t>(Rows * Cols)>(decoder, input, output, assign);
  } else {
    return decode_fixed_matrix<Scalar, static_cast<std::size_t>(Rows), static_cast<std::size_t>(Cols)>(
        decoder, FixedMatrixEncoding::nested_rows, input, output, assign);
  }
}

template <class Scalar, int Rows, int Cols, int Options, int MaxRows, int MaxCols, class Target>
bool decode_eigen_array_coefficients(DecodeAccess<Target>& decoder, ValueView input,
                                     Eigen::Array<Scalar, Rows, Cols, Options, MaxRows, MaxCols>& output) {
  auto assign = [](const auto& values, auto& target) {
    for (int row = 0; row < Rows; ++row) {
      for (int col = 0; col < Cols; ++col) {
        target(row, col) = values[static_cast<std::size_t>(row * Cols + col)];
      }
    }
  };
  if constexpr (Rows == 1 || Cols == 1) {
    return decode_fixed_array<Scalar, static_cast<std::size_t>(Rows * Cols)>(decoder, input, output, assign);
  } else {
    return decode_fixed_matrix<Scalar, static_cast<std::size_t>(Rows), static_cast<std::size_t>(Cols)>(
        decoder, FixedMatrixEncoding::nested_rows, input, output, assign);
  }
}

}  // namespace detail

template <class Scalar, int Rows, int Cols, int Options, int MaxRows, int MaxCols>
struct BindingValueCodec<
    Eigen::Matrix<Scalar, Rows, Cols, Options, MaxRows, MaxCols>,
    std::enable_if_t<(
        Rows != Eigen::Dynamic && Cols != Eigen::Dynamic && Rows > 0 && Cols > 0 && std::is_arithmetic_v<Scalar> &&
        sizeof(Eigen::Matrix<Scalar, Rows, Cols, Options, MaxRows, MaxCols>) <= max_inline_binding_size)>> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input,
                     Eigen::Matrix<Scalar, Rows, Cols, Options, MaxRows, MaxCols>& output) {
    return detail::decode_eigen_coefficients<Scalar, Rows, Cols, Options, MaxRows, MaxCols>(decoder, input, output);
  }
};

template <class Scalar, int Rows, int Cols, int Options, int MaxRows, int MaxCols>
struct BindingValueCodec<
    Eigen::Array<Scalar, Rows, Cols, Options, MaxRows, MaxCols>,
    std::enable_if_t<(
        Rows != Eigen::Dynamic && Cols != Eigen::Dynamic && Rows > 0 && Cols > 0 && std::is_arithmetic_v<Scalar> &&
        sizeof(Eigen::Array<Scalar, Rows, Cols, Options, MaxRows, MaxCols>) <= max_inline_binding_size)>> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input,
                     Eigen::Array<Scalar, Rows, Cols, Options, MaxRows, MaxCols>& output) {
    return detail::decode_eigen_array_coefficients<Scalar, Rows, Cols, Options, MaxRows, MaxCols>(decoder, input,
                                                                                                  output);
  }
};

}  // namespace oascpp

#endif
