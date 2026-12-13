/**
 * @file binding.hpp
 * @brief Umbrella header for runtime and compile-time C++ bindings.
 *
 * This convenience header includes both binding implementations:
 *
 *   - `bindings.hpp`       : runtime, type-erased `Bindings` registry;
 *   - `static_binding.hpp` : compile-time `BindingTraits<T>` decoder.
 *
 * Including both is convenient for normal C++17 builds, but it also pulls in
 * `<typeindex>` through the runtime registry. For `-fno-rtti` projects, include
 * `<oascpp/binding/static_binding.hpp>` directly instead.
 */

#pragma once

#include <oascpp/binding/bindings.hpp>
#include <oascpp/binding/static_binding.hpp>
