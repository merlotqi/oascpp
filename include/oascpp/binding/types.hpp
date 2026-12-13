/**
 * @file types.hpp
 * @brief Result and descriptor types shared by runtime and static bindings.
 *
 * Design notes
 * ------------
 * This header defines the common vocabulary of the binding subsystem. It is
 * deliberately kept free of runtime registries and schema internals so that
 * both binding implementations can share the same public result type and the
 * same small descriptor shapes.
 *
 * There are two binding execution models in this library:
 *
 *   1. Runtime `Bindings` (see bindings.hpp):
 *      descriptors are passed to `bind()` at startup, copied into owned data,
 *      and stored in type-erased decoder objects. This supports dynamic
 *      composition at the cost of a `std::type_index` lookup and an indirect
 *      call per complex value.
 *
 *   2. Static bindings (see static_binding.hpp):
 *      descriptors are passed to `OASCPP_STATIC_BIND` / `OASCPP_STATIC_ENUM` /
 *      `OASCPP_STATIC_VARIANT` and become `constexpr` data in
 *      `BindingTraits<T>`. There is no registry, no RTTI, and no indirect call;
 *      the decoder is generated from the target C++ type through `if constexpr`.
 *
 * `FieldDescriptor`, `VariantCase`, `VariantDefault`, and `EnumEntry` are the
 * shared source-level syntax for both models. They are small aggregate values
 * and are usable in constant expressions. The `string_view` members are
 * borrows: static bindings normally use string literals, while runtime
 * `Bindings` copies them into owned `std::string` storage before registration.
 *
 * `DecodeResult<T>` is a `variant<T, ValidationResult>` rather than a
 * `variant<T, Error>`. Decoding walks a whole object graph, so it must be able
 * to accumulate multiple field-level diagnostics. It also carries target
 * resolution failures that happen before binding begins. Accessors therefore
 * require the caller to check `has_value()` first; misuse is a programming
 * error and is asserted in debug builds, not converted into an exception.
 *
 * Error identity is `std::error_code`. Core structural failures use
 * `CoreError`, schema keyword failures use `schema::SchemaError`, and binding
 * registration failures use `BindingError`. User-defined error categories may
 * flow through `bind_custom()` unchanged.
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

  // value_or() keeps the same shape as std::optional: it returns the stored
  // value on success and a converted fallback on failure. The rvalue overload
  // moves the stored value out instead of copying it.
  template <class U>
  [[nodiscard]] T value_or(U&& fallback) const& {
    return has_value() ? value() : static_cast<T>(std::forward<U>(fallback));
  }
  template <class U>
  [[nodiscard]] T value_or(U&& fallback) && {
    return has_value() ? std::move(*this).value() : static_cast<T>(std::forward<U>(fallback));
  }

  // map() is intentionally result-preserving. On failure the original
  // ValidationResult is forwarded to the new DecodeResult<Out>, so diagnostic
  // paths are not lost when callers chain transformations.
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
  // Bindings constructs directly from the two alternatives when it knows the
  // branch. Public callers use from_value()/from_diagnostics() so that the
  // variant index and the semantic meaning of each branch stay synchronized.
  friend class Bindings;

  DecodeResult(std::in_place_index_t<0>, T value) : storage_(std::in_place_index<0>, std::move(value)) {}
  DecodeResult(std::in_place_index_t<1>, ValidationResult errors)
      : storage_(std::in_place_index<1>, std::move(errors)) {}

  // A successful decode owns a fully constructed T. A failed decode owns a
  // ValidationResult that may contain diagnostics from several nested fields.
  // It deliberately does not store a partially decoded T: callers should not
  // observe an object that failed to satisfy its binding contract.
  std::variant<T, ValidationResult> storage_;
};

// Descriptors are intentionally plain aggregates. They carry two pieces of
// information: the JSON member name and the C++ pointer-to-member that names
// the destination. A pointer-to-member is not a pointer to an object; it is an
// offset-like value that is only meaningful when applied to an instance with
// `output.*member`. This is what lets the decoder write directly to the field.
template <class Owner, class Member>
struct FieldDescriptor {
  // The name is a view because descriptors are usually created from string
  // literals in constant expressions. Runtime Bindings copies it into an owned
  // string before storing the descriptor in its registry.
  std::string_view name;

  // Pointer-to-member typed against the owner and the member type. Applying it
  // to `Owner&` yields `Member&`, which the recursive decoder writes into.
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

// A discriminator mapping: when the JSON discriminator property equals `tag`,
// decode the whole input as the std::variant alternative `Alt`.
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

// Fallback alternative for a missing or unrecognized discriminator tag. At
// most one default is accepted by bind()/OASCPP_STATIC_VARIANT.
template <class Alt>
struct VariantDefault {
  using type = Alt;
};

template <class Alt>
[[nodiscard]] constexpr VariantDefault<Alt> variant_default() noexcept {
  return {};
}

// One row of a compile-time or runtime enum conversion table. `name` is the
// JSON string; `value` is the C++ enumerator to write into the destination.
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
  // This option affects only decoding. Schema validation still sees the original
  // instance, so a property that is `required` must be present before defaults
  // are considered.
  bool apply_defaults = true;
};

}  // namespace oascpp
