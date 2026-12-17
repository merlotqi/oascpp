/**
 * @file ext.hpp
 * @brief Optional binding codecs for installed third-party math libraries.
 *
 * Integrating a library here is header-only and has no link-time dependency.
 * Extensions are opt-in: the binding headers never include this file, so a
 * translation unit pays for Eigen, GLM, or colorcpp headers only when it
 * includes this header (or one of the individual `ext/<library>.hpp` headers)
 * explicitly, after `<oascpp/binding.hpp>` or
 * `<oascpp/binding/static_binding.hpp>`. Each extension header checks for its
 * own dependency and compiles to nothing when that dependency is unavailable.
 *
 * Including the extension header in one translation unit and omitting it in
 * another that decodes the same library type gives those translation units
 * different `BindingValueCodec` specialisations. Include it consistently in
 * every translation unit that decodes the third-party types.
 */

#pragma once

#include <oascpp/binding/ext/colorcpp.hpp>
#include <oascpp/binding/ext/eigen.hpp>
#include <oascpp/binding/ext/glm.hpp>
