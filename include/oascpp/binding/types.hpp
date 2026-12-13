/**
 * @file types.hpp
 * @brief Result and descriptor types shared by runtime and static bindings.
 */

#pragma once

#include <cassert>
#include <oascpp/binding/error.hpp>
#include <oascpp/error.hpp>
#include <oascpp/schema/error.hpp>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace oascpp {

/**
 * @brief Either a decoded value of type T or accumulated decode diagnostics.
 * @tparam T Decoded C++ type; must be default-constructible for the decode paths.
 * @note On failure there is no T; callers must check has_value() before value().
 *       Diagnostics accumulate across fields, and target-resolution failures are
 *       reported here too, not thrown.
 */
template <class T>
class DecodeResult {
 public:
  [[nodiscard]] static DecodeResult<T> from_value(T value) {
    return DecodeResult<T>(std::in_place_index<0>, std::move(value));
  }
  [[nodiscard]] static DecodeResult<T> from_diagnostics(ValidationResult errors) {
    return DecodeResult<T>(std::in_place_index<1>, std::move(errors));
  }

  [[nodiscard]] bool has_value() const noexcept { return storage_.index() == 0; }
  explicit operator bool() const noexcept { return has_value(); }

  // Accessors require the matching alternative: value() needs has_value(),
  // diagnostics() needs !has_value().
  [[nodiscard]] T& value() & noexcept {
    assert(has_value());
    return *std::get_if<0>(&storage_);
  }
  [[nodiscard]] const T& value() const& noexcept {
    assert(has_value());
    return *std::get_if<0>(&storage_);
  }
  [[nodiscard]] T&& value() && noexcept {
    assert(has_value());
    return std::move(*std::get_if<0>(&storage_));
  }
  [[nodiscard]] const ValidationResult& diagnostics() const& noexcept {
    assert(!has_value());
    return *std::get_if<1>(&storage_);
  }
  [[nodiscard]] const ValidationResult& error() const& noexcept { return diagnostics(); }

  [[nodiscard]] T* operator->() noexcept {
    assert(has_value());
    return std::get_if<0>(&storage_);
  }
  [[nodiscard]] const T* operator->() const noexcept {
    assert(has_value());
    return std::get_if<0>(&storage_);
  }

  [[nodiscard]] T& operator*() & noexcept { return value(); }
  [[nodiscard]] const T& operator*() const& noexcept { return value(); }
  [[nodiscard]] T&& operator*() && noexcept { return std::move(*this).value(); }

  template <class U>
  [[nodiscard]] T value_or(U&& fallback) const& {
    return has_value() ? value() : static_cast<T>(std::forward<U>(fallback));
  }
  template <class U>
  [[nodiscard]] T value_or(U&& fallback) && {
    return has_value() ? std::move(*this).value() : static_cast<T>(std::forward<U>(fallback));
  }

  template <class Fn>
  [[nodiscard]] auto map(Fn&& fn) const& -> DecodeResult<std::decay_t<decltype(std::forward<Fn>(fn)(value()))>> {
    using Out = std::decay_t<decltype(std::forward<Fn>(fn)(value()))>;
    if (!has_value()) {
      return DecodeResult<Out>::from_diagnostics(diagnostics());
    }
    return DecodeResult<Out>::from_value(std::forward<Fn>(fn)(value()));
  }
  template <class Fn>
  [[nodiscard]] auto map(
      Fn&& fn) && -> DecodeResult<std::decay_t<decltype(std::forward<Fn>(fn)(std::move(*this).value()))>> {
    using Out = std::decay_t<decltype(std::forward<Fn>(fn)(std::move(*this).value()))>;
    if (!has_value()) {
      return DecodeResult<Out>::from_diagnostics(std::move(*std::get_if<1>(&storage_)));
    }
    return DecodeResult<Out>::from_value(std::forward<Fn>(fn)(std::move(*this).value()));
  }

 private:
  friend class Bindings;

  DecodeResult(std::in_place_index_t<0>, T value) : storage_(std::in_place_index<0>, std::move(value)) {}
  DecodeResult(std::in_place_index_t<1>, ValidationResult errors)
      : storage_(std::in_place_index<1>, std::move(errors)) {}

  std::variant<T, ValidationResult> storage_;
};

// Factory functions below build constexpr descriptors for bind() and the OASCPP_STATIC_* macros.
template <class Owner, class Member>
struct FieldDescriptor {
  std::string_view name;
  Member Owner::* member;
};

template <class Owner, class Member>
using BoundField = FieldDescriptor<Owner, Member>;

template <class Owner, class Member>
using StaticField = FieldDescriptor<Owner, Member>;

template <class Owner, class Member>
[[nodiscard]] constexpr FieldDescriptor<Owner, Member> field(std::string_view name, Member Owner::* member) noexcept {
  return {name, member};
}

template <class Owner, class Member>
[[nodiscard]] constexpr FieldDescriptor<Owner, Member> static_field(std::string_view name,
                                                                    Member Owner::* member) noexcept {
  return field(name, member);
}

template <class Alt>
struct VariantCase {
  using type = Alt;
  std::string_view tag;
};

template <class Alt>
using StaticVariantCase = VariantCase<Alt>;

template <class Alt>
[[nodiscard]] constexpr VariantCase<Alt> variant_case(std::string_view tag) noexcept {
  return {tag};
}

template <class Alt>
[[nodiscard]] constexpr VariantCase<Alt> static_variant_case(std::string_view tag) noexcept {
  return variant_case<Alt>(tag);
}

template <class Alt>
struct VariantDefault {
  using type = Alt;
};

template <class Alt>
[[nodiscard]] constexpr VariantDefault<Alt> variant_default() noexcept {
  return {};
}

template <class E>
struct EnumEntry {
  std::string_view name;
  E value;
};

template <class E>
[[nodiscard]] constexpr EnumEntry<E> enum_entry(std::string_view name, E value) noexcept {
  return {name, value};
}

/**
 * @brief Options controlling the decode step after validation.
 * @note Schema-driven decodes read SchemaNode::annotations for default values.
 */
struct DecodeOptions {
  // When a compiled schema is supplied, fill missing object fields from the
  // schema's `default` annotation (if present) before reporting missing_field.
  bool apply_defaults = true;
};

}  // namespace oascpp
