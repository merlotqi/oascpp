/**
 * @file colorcpp.hpp
 * @brief colorcpp value codecs for colorcpp::core color types.
 *
 * Including this header enables compile-time decoding for the color values
 * defined by colorcpp (RGB, HSL, HSV, HWB, CMYK, CIELAB/CIELCH, OkLab/OkLCH,
 * XYZ, and the wide-gamut RGB families) in both `Bindings::decode<T>()` and
 * `oascpp::decode<T>()`.
 *
 * Two JSON representations are accepted:
 *
 *  - a string parsed as a CSS Color 4 color by colorcpp's CSS parser
 *    (for example `"#3366CC"`, `"rgb(51 102 204)"`, or `"hsl(120 100% 50%)"`);
 *  - an array containing exactly `T::channels` numbers in the model's channel
 *    order (for example `[51, 102, 204]` for rgba8, or `[0.2, 0.4, 0.8]` for
 *    rgbf).
 *
 * Dynamic or non-core colorcpp types are not registered here. Include this
 * header explicitly after `<oascpp/binding.hpp>` or
 * `<oascpp/binding/static_binding.hpp>`; those headers do not include
 * extension headers. Predefine `OASCPP_HAS_COLORCPP` to 0 or 1 to override
 * dependency detection.
 */

#pragma once

// Callers may predefine OASCPP_HAS_COLORCPP to 0 or 1 to override detection.
#if !defined(OASCPP_HAS_COLORCPP)
#if defined(__has_include)
#if __has_include(<colorcpp/core/core.hpp>)
#define OASCPP_HAS_COLORCPP 1
#else
#define OASCPP_HAS_COLORCPP 0
#endif
#else
#define OASCPP_HAS_COLORCPP 0
#endif
#endif

#if OASCPP_HAS_COLORCPP

#include <array>
#include <colorcpp/core/core.hpp>
#include <colorcpp/io/css.hpp>
#include <cstddef>
#include <oascpp/binding/codec.hpp>
#include <oascpp/binding/detail/decode_core.hpp>
#include <type_traits>
#include <utility>

namespace oascpp::detail {

template <class T, class = void>
struct is_colorcpp_color : std::false_type {};

template <class T>
struct is_colorcpp_color<
    T, std::void_t<typename T::channels_tuple, typename T::value_type, typename T::trait_model, decltype(T::channels)>>
    : std::true_type {};

template <class T>
inline constexpr bool is_colorcpp_color_v = is_colorcpp_color<T>::value;

template <class Color, class Values, std::size_t... Indices>
void assign_colorcpp_channels(Color& target, const Values& values, std::index_sequence<Indices...>) {
  ((target.template get_index<Indices>() = values[Indices]), ...);
}

}  // namespace oascpp::detail

namespace oascpp {

template <class T>
struct BindingValueCodec<T, std::enable_if_t<detail::is_colorcpp_color_v<T>>> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, T& output) {
    if (input.is_string()) {
      const auto parsed = colorcpp::io::css::parse_css_color<T>(input.as_string());
      if (!parsed) {
        return decoder.context().report(CoreError::invalid_value, "invalid CSS color string", input,
                                        "CSS color string");
      }
      output = *parsed;
      return true;
    }

    if (input.is_array()) {
      using Element = typename T::value_type;
      constexpr std::size_t count = T::channels;
      static_assert(detail::is_inline_binding_value<Element>,
                    "colorcpp channels must be small arithmetic values with trivial destruction");
      return decode_fixed_array<Element, count>(decoder, input, output, [](const auto& values, T& target) {
        detail::assign_colorcpp_channels(target, values, std::make_index_sequence<T::channels>{});
      });
    }

    return decoder.context().report(schema::SchemaError::type_mismatch,
                                    "expected a CSS color string or a channel array", input, "string or array");
  }
};

}  // namespace oascpp

#endif
