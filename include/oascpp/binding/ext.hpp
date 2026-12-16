/**
 * @file ext.hpp
 * @brief Optional binding codecs for installed third-party math libraries.
 *
 * Integrating a library here is header-only and has no link-time dependency.
 * The include paths decide whether an integration is visible in this
 * translation unit: each extension header checks for its own dependency and
 * compiles to nothing when that dependency is unavailable.
 */

#pragma once

#include <oascpp/binding/ext/colorcpp.hpp>
#include <oascpp/binding/ext/eigen.hpp>
#include <oascpp/binding/ext/glm.hpp>
