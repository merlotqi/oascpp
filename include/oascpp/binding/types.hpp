#pragma once

#include <oascpp/error.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace oascpp {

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

  [[nodiscard]] T& value() & { return std::get<0>(storage_); }
  [[nodiscard]] const T& value() const& { return std::get<0>(storage_); }
  [[nodiscard]] T&& value() && { return std::get<0>(std::move(storage_)); }
  [[nodiscard]] const ValidationResult& diagnostics() const& { return std::get<1>(storage_); }

 private:
  friend class Bindings;

  DecodeResult(std::in_place_index_t<0>, T value) : storage_(std::in_place_index<0>, std::move(value)) {}
  DecodeResult(std::in_place_index_t<1>, ValidationResult errors)
      : storage_(std::in_place_index<1>, std::move(errors)) {}

  std::variant<T, ValidationResult> storage_;
};

template <class Owner, class Member>
struct BoundField {
  std::string name;
  Member Owner::* member;
};

template <class Owner, class Member>
[[nodiscard]] BoundField<Owner, Member> field(std::string_view name, Member Owner::* member) {
  return {std::string(name), member};
}

template <class Alt>
struct VariantCase {
  using type = Alt;
  std::string tag;
};

template <class Alt>
[[nodiscard]] VariantCase<Alt> variant_case(std::string_view tag) {
  return {std::string(tag)};
}

template <class Alt>
struct VariantDefault {
  using type = Alt;
};

template <class Alt>
[[nodiscard]] constexpr VariantDefault<Alt> variant_default() noexcept {
  return {};
}

template <class Owner, class Member>
struct StaticField {
  std::string_view name;
  Member Owner::* member;
};

template <class Owner, class Member>
[[nodiscard]] constexpr StaticField<Owner, Member> static_field(std::string_view name,
                                                                Member Owner::* member) noexcept {
  return {name, member};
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

template <class Alt>
struct StaticVariantCase {
  using type = Alt;
  std::string_view tag;
};

template <class Alt>
[[nodiscard]] constexpr StaticVariantCase<Alt> static_variant_case(std::string_view tag) noexcept {
  return {tag};
}

struct DecodeOptions {
  // When a compiled schema is supplied, fill missing object fields from the
  // schema's `default` annotation (if present) before reporting missing_field.
  bool apply_defaults = true;
};

}  // namespace oascpp
