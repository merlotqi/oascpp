/**
 * @file bindings.hpp
 * @brief Runtime, type-erased binding registry for decoding ValueView into C++ types.
 */

#pragma once

#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <oascpp/binding/detail/decode_helpers.hpp>
#include <oascpp/binding/detail/traits.hpp>
#include <oascpp/binding/types.hpp>
#include <oascpp/error.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/inspect.hpp>
#include <oascpp/value.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace oascpp {

/**
 * @brief Runtime registry of decoders, populated once at application startup.
 * @note A fully registered const Bindings instance is safe to share across decodes.
 */
class Bindings {
 public:
  /** @brief Registers a struct with mapped member fields; rejects duplicate types. */
  template <class T, class... Fields>
  [[nodiscard]] Result<void> bind(Fields... fields) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    if (decoders_.find(typeid(T)) != decoders_.end() || custom_decoders_.find(typeid(T)) != custom_decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    auto owned_fields = std::make_tuple(own_field(fields)...);
    const auto decode = [owned_fields = std::move(owned_fields)](const Bindings& bindings,
                                                                 detail::DecodeContext& context, ValueView input,
                                                                 void* destination) {
      static_cast<void>(bindings);
      static_cast<void>(context);
      static_cast<void>(input);
      auto& output = *static_cast<T*>(destination);
      static_cast<void>(output);
      bool ok = true;
      std::apply([&](const auto&... f) { ((ok = bindings.decode_member(context, input, output, f) && ok), ...); },
                 owned_fields);
      return ok;
    };
    const auto verify = [](const Bindings& bindings, std::vector<std::type_index>& visited) -> Result<void> {
      static_cast<void>(bindings);
      static_cast<void>(visited);
      Result<void> res;
      static_cast<void>(
          ((res = bindings.verify_type<typename decltype(member_tag(std::declval<Fields>()))::type>(visited),
            res.has_value()) &&
           ...));
      return res;
    };
    decoders_.emplace(typeid(T), decode);
    verifiers_.emplace(typeid(T), verify);
    return Result<void>{};
  }

  /** @brief Registers string-to-enumerator mappings; unknown strings report enum_mismatch. */
  template <class E>
  [[nodiscard]] Result<void> bind_enum(std::initializer_list<std::pair<std::string_view, E>> entries) {
    static_assert(!std::is_const_v<E> && !std::is_volatile_v<E> && !std::is_reference_v<E>,
                  "bound type must be an unqualified non-reference type");
    static_assert(std::is_enum_v<E>, "bind_enum requires an enum type");
    if (decoders_.find(typeid(E)) != decoders_.end() || custom_decoders_.find(typeid(E)) != custom_decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    std::vector<std::pair<std::string, E>> table;
    table.reserve(entries.size());
    for (const auto& entry : entries) {
      table.emplace_back(std::string(entry.first), entry.second);
    }
    const auto decode = [table = std::move(table)](const Bindings&, detail::DecodeContext& context, ValueView input,
                                                   void* destination) {
      if (!input.is_string()) {
        return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a string for enum", input,
                              "string");
      }
      const std::string_view text = input.as_string();
      for (const auto& entry : table) {
        if (entry.first == text) {
          *static_cast<E*>(destination) = entry.second;
          return true;
        }
      }
      return context.report(oascpp::schema::SchemaError::enum_mismatch, "unknown enum value", input);
    };
    decoders_.emplace(typeid(E), decode);
    return Result<void>{};
  }

  /** @brief Registers a custom ValueView -> Result<T> decoder for a domain type. */
  template <class T, class Fn>
  [[nodiscard]] Result<void> bind_custom(Fn&& decoder) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(!detail::is_bound_optional<T>, "bind_custom registers T directly, not std::optional<T>");
    if (custom_decoders_.find(typeid(T)) != custom_decoders_.end() || decoders_.find(typeid(T)) != decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    auto fn = std::make_shared<std::decay_t<Fn>>(std::forward<Fn>(decoder));
    const auto decode = [fn = std::move(fn)](const Bindings&, detail::DecodeContext& context, ValueView input,
                                             void* destination) {
      Result<T> res = (*fn)(input);
      if (!res) {
        return context.report(res.error().code, res.error().message, input);
      }
      *static_cast<T*>(destination) = std::move(res).value();
      return true;
    };
    custom_decoders_.emplace(typeid(T), decode);
    return Result<void>{};
  }

  /**
   * @brief Registers a discriminated std::variant with one optional default case.
   * @note @p discriminator_property corresponds to OpenAPI discriminator.propertyName;
   *       each tag matches one discriminator mapping value. A missing or unknown tag
   *       falls back to variant_default() when present, otherwise reports an error.
   *       Unregistered std::variant fields instead try each alternative with oneOf semantics.
   */
  template <class Variant, class... Cases>
  [[nodiscard]] Result<void> bind_variant(std::string_view discriminator_property, Cases... cases) {
    static_assert(!std::is_const_v<Variant> && !std::is_volatile_v<Variant> && !std::is_reference_v<Variant>,
                  "bound type must be an unqualified non-reference type");
    static_assert(detail::is_bound_variant<Variant>, "bind_variant requires a std::variant type");
    static_assert(sizeof...(Cases) > 0, "bind_variant requires at least one variant_case or variant_default");
    static_assert(((detail::is_variant_case<Cases> || detail::is_variant_default<Cases>) && ...),
                  "bind_variant arguments must be variant_case or variant_default");
    static_assert(((detail::is_variant_default<Cases> ? 1 : 0) + ...) <= 1,
                  "bind_variant accepts at most one variant_default");
    static_assert((detail::is_variant_alternative<typename Cases::type, Variant> && ...),
                  "variant_case / variant_default type must be an alternative of Variant");
    if (decoders_.find(typeid(Variant)) != decoders_.end() ||
        custom_decoders_.find(typeid(Variant)) != custom_decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    std::vector<std::string_view> seen_tags;
    seen_tags.reserve(sizeof...(Cases));
    bool duplicate_tag = false;
    const auto check_case = [&](const auto& c) {
      if constexpr (detail::is_variant_case<std::decay_t<decltype(c)>>) {
        for (std::string_view prev : seen_tags) {
          if (prev == c.tag) {
            duplicate_tag = true;
            return;
          }
        }
        seen_tags.push_back(c.tag);
      } else {
        static_cast<void>(c);
      }
    };
    (check_case(cases), ...);
    if (duplicate_tag) {
      return Error{CoreError::invalid_value, "duplicate discriminator tag"};
    }
    auto owned_cases = std::make_tuple(own_variant_case(cases)...);
    const auto decode = [prop = std::string(discriminator_property), owned_cases = std::move(owned_cases)](
                            const Bindings& bindings, detail::DecodeContext& context, ValueView input,
                            void* destination) {
      constexpr bool has_default = (detail::is_variant_default<Cases> || ...);
      if (!input.is_object()) {
        return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an object", input, "object");
      }
      [[maybe_unused]] const auto try_default = [&]() -> bool {
        bool ok = false;
        std::apply(
            [&](const auto&... c) {
              const auto run_default = [&]([[maybe_unused]] const auto& item) {
                using CaseType = std::decay_t<decltype(item)>;
                if constexpr (detail::is_variant_default<CaseType>) {
                  using Alt = typename CaseType::type;
                  Alt alt{};
                  ok = bindings.decode_value(context, input, alt);
                  if (ok) {
                    static_cast<Variant*>(destination)->template emplace<Alt>(std::move(alt));
                  }
                }
              };
              (run_default(c), ...);
            },
            owned_cases);
        return ok;
      };
      const ValueView disc = input.find(prop);
      if (!disc.valid()) {
        if constexpr (has_default) {
          return try_default();
        } else {
          context.push_key(prop);
          context.report(CoreError::missing_field, "discriminator property is missing", disc);
          context.pop_back();
          return false;
        }
      }
      if (!disc.is_string()) {
        context.push_key(prop);
        context.report(oascpp::schema::SchemaError::type_mismatch, "discriminator property must be a string", disc,
                       "string");
        context.pop_back();
        return false;
      }
      const std::string_view tag = disc.as_string();
      bool ok = false;
      const bool matched = std::apply(
          [&](const auto&... c) -> bool {
            const auto try_case = [&](const auto& item) -> bool {
              using CaseType = std::decay_t<decltype(item)>;
              if constexpr (!detail::is_variant_default<CaseType>) {
                if (tag != item.tag) {
                  return false;
                }
                using Alt = typename CaseType::type;
                Alt alt{};
                ok = bindings.decode_value(context, input, alt);
                if (ok) {
                  static_cast<Variant*>(destination)->template emplace<Alt>(std::move(alt));
                }
                return true;
              } else {
                static_cast<void>(item);
                static_cast<void>(tag);
                return false;
              }
            };
            return (try_case(c) || ...);
          },
          owned_cases);
      if (!matched) {
        if constexpr (has_default) {
          return try_default();
        } else {
          context.push_key(prop);
          context.report(oascpp::schema::SchemaError::enum_mismatch, "unknown discriminator value", disc);
          context.pop_back();
          return false;
        }
      }
      return ok;
    };
    const auto verify = [](const Bindings& bindings, std::vector<std::type_index>& visited) -> Result<void> {
      Result<void> res;
      static_cast<void>(((res = bindings.verify_type<typename Cases::type>(visited), res.has_value()) && ...));
      return res;
    };
    decoders_.emplace(typeid(Variant), decode);
    verifiers_.emplace(typeid(Variant), verify);
    return Result<void>{};
  }

  /**
   * @brief Verifies at startup that T and every reachable nested type are registered.
   * @return Empty Result on success, or BindingError::not_registered on the first missing type.
   */
  template <class T>
  [[nodiscard]] Result<void> verify() const {
    std::vector<std::type_index> visited;
    return verify_type<T>(visited);
  }

  /** @brief Decodes @p input into T using the registered decoders only. */
  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView input) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    detail::DecodeContext context;
    T output{};
    if (decode_value(context, input, output)) {
      return DecodeResult<T>(std::in_place_index<0>, std::move(output));
    }
    return DecodeResult<T>(std::in_place_index<1>, std::move(context.errors));
  }

  /**
   * @brief Decodes @p input with the compiled schema at @p entry guiding child lookups.
   * @note With DecodeOptions::apply_defaults, missing fields can be filled from schema defaults.
   */
  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView input, const schema::CompiledSchema& schema, schema::SchemaId entry,
                                       DecodeOptions options = {}) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    detail::DecodeContext context;
    context.schema = &schema;
    context.current_schema = entry;
    context.options = options;
    T output{};
    if (decode_value(context, input, output)) {
      return DecodeResult<T>(std::in_place_index<0>, std::move(output));
    }
    return DecodeResult<T>(std::in_place_index<1>, std::move(context.errors));
  }

 private:
  template <class T>
  struct TypeTag {
    using type = T;
  };

  template <class Owner, class Member>
  struct OwnedField {
    std::string name;
    Member Owner::* member;
  };

  template <class Owner, class Member>
  static OwnedField<Owner, Member> own_field(const FieldDescriptor<Owner, Member>& f) {
    return {std::string(f.name), f.member};
  }

  template <class Owner, class Member>
  static TypeTag<Member> member_tag(const FieldDescriptor<Owner, Member>&) noexcept {
    return {};
  }

  template <class Alt>
  struct OwnedVariantCase {
    using type = Alt;
    std::string tag;
  };

  template <class Alt>
  static OwnedVariantCase<Alt> own_variant_case(const VariantCase<Alt>& c) {
    return {std::string(c.tag)};
  }

  template <class Alt>
  static VariantDefault<Alt> own_variant_case(const VariantDefault<Alt>& c) noexcept {
    return c;
  }

  static bool contains_type(const std::vector<std::type_index>& visited, std::type_index key) noexcept {
    for (const std::type_index& entry : visited) {
      if (entry == key) {
        return true;
      }
    }
    return false;
  }

  template <std::size_t I, class Variant>
  Result<void> verify_variant_alternatives(std::vector<std::type_index>& visited) const {
    if constexpr (I < std::variant_size_v<Variant>) {
      auto res = verify_type<std::variant_alternative_t<I, Variant>>(visited);
      if (!res) {
        return res;
      }
      return verify_variant_alternatives<I + 1, Variant>(visited);
    } else {
      static_cast<void>(visited);
      return Result<void>{};
    }
  }

  template <class T>
  Result<void> verify_type(std::vector<std::type_index>& visited) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    if constexpr (detail::is_bound_optional<T>) {
      return verify_type<typename T::value_type>(visited);
    } else {
      if (custom_decoders_.find(typeid(T)) != custom_decoders_.end()) {
        return Result<void>{};
      }
      if constexpr (std::is_same_v<T, bool> || std::is_arithmetic_v<T> || std::is_same_v<T, std::string>) {
        return Result<void>{};
      } else if constexpr (detail::is_bound_vector<T>) {
        return verify_type<typename T::value_type>(visited);
      } else if constexpr (detail::is_bound_map<T>) {
        return verify_type<typename T::mapped_type>(visited);
      } else if constexpr (std::is_enum_v<T>) {
        if (decoders_.find(typeid(T)) == decoders_.end()) {
          return Error{BindingError::not_registered, "C++ enum type has no registered binding"};
        }
        return Result<void>{};
      } else if constexpr (detail::is_bound_variant<T>) {
        const std::type_index key(typeid(T));
        if (contains_type(visited, key)) {
          return Result<void>{};
        }
        visited.push_back(key);
        const auto verifier = verifiers_.find(key);
        if (verifier != verifiers_.end()) {
          return verifier->second(*this, visited);
        }
        return verify_variant_alternatives<0, T>(visited);
      } else {
        static_assert(std::is_class_v<T>, "Unsupported oascpp binding type");
        const std::type_index key(typeid(T));
        if (decoders_.find(key) == decoders_.end()) {
          return Error{BindingError::not_registered, "C++ type has no registered object binding"};
        }
        if (contains_type(visited, key)) {
          return Result<void>{};
        }
        visited.push_back(key);
        const auto verifier = verifiers_.find(key);
        if (verifier != verifiers_.end()) {
          return verifier->second(*this, visited);
        }
        return Result<void>{};
      }
    }
  }

  template <class T, class Owner, class Member>
  bool decode_member(detail::DecodeContext& context, ValueView input, T& output,
                     const OwnedField<Owner, Member>& field) const {
    context.push_key(field.name);
    const schema::SchemaId saved_schema = context.current_schema;
    ValueView member_view = input.find(field.name);
    const bool want_default = !member_view.valid() && context.options.apply_defaults;
    if (context.schema != nullptr && saved_schema != schema::no_schema &&
        (want_default || detail::needs_child_schema<Member>)) {
      schema::SchemaId direct = schema::no_schema;
      if (schema::try_direct_property_schema(*context.schema, saved_schema, field.name, direct)) {
        context.current_schema = direct;
        if (want_default && direct != schema::no_schema) {
          const ValueView def = detail::lookup_schema_default(*context.schema, direct);
          if (def.valid()) {
            member_view = def;
          }
        }
      } else {
        const std::vector<schema::SchemaId> candidates =
            schema::property_schemas(*context.schema, saved_schema, field.name);
        context.current_schema = candidates.empty() ? schema::no_schema : candidates.front();
        if (want_default) {
          for (const schema::SchemaId cand : candidates) {
            const ValueView def = detail::lookup_schema_default(*context.schema, cand);
            if (def.valid()) {
              member_view = def;
              break;
            }
          }
        }
      }
    }
    const bool ok = decode_value(context, member_view, output.*field.member);
    context.current_schema = saved_schema;
    context.pop_back();
    return ok;
  }

  template <class T>
  bool decode_value(detail::DecodeContext& context, ValueView input, T& output) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    if (!input.valid() && !detail::is_bound_optional<T>) {
      return context.report(CoreError::missing_field, "value needed by the C++ binding is missing", input);
    }
    if constexpr (detail::is_bound_optional<T>) {
      if (!input.valid() || input.is_null()) {
        output.reset();
        return true;
      }
      return decode_value(context, input, output.emplace());
    } else {
      const auto custom = custom_decoders_.find(typeid(T));
      if (custom != custom_decoders_.end()) {
        return custom->second(*this, context, input, std::addressof(output));
      }
      if constexpr (std::is_same_v<T, bool>) {
        if (!input.is_boolean()) {
          return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a boolean", input, "boolean");
        }
        output = input.as_boolean();
        return true;
      } else if constexpr (std::is_integral_v<T>) {
        if (!input.is_number()) {
          return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an integer", input, "integer");
        }
        if (!detail::assign_integer(input.as_number(), output)) {
          return context.report(CoreError::invalid_value, "value cannot be represented as the C++ integer type", input,
                                "integer in range");
        }
        return true;
      } else if constexpr (std::is_floating_point_v<T>) {
        if (!input.is_number()) {
          return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a number", input, "number");
        }
        const double value = input.as_double();
        if (!std::isfinite(value) || value < std::numeric_limits<T>::lowest() ||
            value > std::numeric_limits<T>::max()) {
          return context.report(CoreError::invalid_value, "value is outside the C++ floating-point range", input,
                                "finite number in range");
        }
        output = static_cast<T>(value);
        return true;
      } else if constexpr (std::is_same_v<T, std::string>) {
        if (!input.is_string()) {
          return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a string", input, "string");
        }
        output = input.as_string();
        return true;
      } else if constexpr (detail::is_bound_vector<T>) {
        if (!input.is_array()) {
          return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an array", input, "array");
        }
        output.clear();
        output.reserve(input.size());
        bool ok = true;
        const schema::SchemaId saved_schema = context.current_schema;
        std::size_t index = 0;
        for (ValueView child : input) {
          if constexpr (detail::needs_child_schema<typename T::value_type>) {
            if (context.schema != nullptr && saved_schema != schema::no_schema) {
              schema::SchemaId direct = schema::no_schema;
              if (schema::try_direct_item_schema(*context.schema, saved_schema, index, direct)) {
                context.current_schema = direct;
              } else {
                const std::vector<schema::SchemaId> candidates =
                    schema::item_schemas(*context.schema, saved_schema, index);
                context.current_schema = candidates.empty() ? schema::no_schema : candidates.front();
              }
            }
          }
          context.push_index(index++);
          typename T::value_type element{};
          if (decode_value(context, child, element)) {
            output.push_back(std::move(element));
          } else {
            ok = false;
          }
          context.pop_back();
          context.current_schema = saved_schema;
        }
        return ok;
      } else if constexpr (detail::is_bound_map<T>) {
        if (!input.is_object()) {
          return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an object", input, "object");
        }
        output.clear();
        bool ok = true;
        const schema::SchemaId saved_schema = context.current_schema;
        for (ValueView member : input) {
          if constexpr (detail::needs_child_schema<typename T::mapped_type>) {
            if (context.schema != nullptr && saved_schema != schema::no_schema) {
              schema::SchemaId direct = schema::no_schema;
              if (schema::try_direct_property_schema(*context.schema, saved_schema, member.key(), direct)) {
                context.current_schema = direct;
              } else {
                const std::vector<schema::SchemaId> candidates =
                    schema::property_schemas(*context.schema, saved_schema, member.key());
                context.current_schema = candidates.empty() ? schema::no_schema : candidates.front();
              }
            }
          }
          context.push_key(member.key());
          typename T::mapped_type val{};
          if (decode_value(context, member, val)) {
            output.insert_or_assign(std::string(member.key()), std::move(val));
          } else {
            ok = false;
          }
          context.pop_back();
          context.current_schema = saved_schema;
        }
        return ok;
      } else if constexpr (std::is_enum_v<T>) {
        const auto decoder = decoders_.find(typeid(T));
        if (decoder == decoders_.end()) {
          return context.report(BindingError::not_registered, "C++ enum type has no registered binding", input);
        }
        return decoder->second(*this, context, input, std::addressof(output));
      } else if constexpr (detail::is_bound_variant<T>) {
        const auto decoder = decoders_.find(typeid(T));
        if (decoder != decoders_.end()) {
          return decoder->second(*this, context, input, std::addressof(output));
        }
        return decode_variant_one_of(context, input, output);
      } else {
        static_assert(std::is_class_v<T>, "Unsupported oascpp binding type");
        const auto decoder = decoders_.find(typeid(T));
        if (decoder == decoders_.end()) {
          return context.report(BindingError::not_registered, "C++ type has no registered object binding", input);
        }
        if (!input.is_object()) {
          return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an object", input, "object");
        }
        return decoder->second(*this, context, input, std::addressof(output));
      }
    }
  }

  template <std::size_t I, class Variant>
  void decode_variant_one_of_step(const detail::DecodeContext& context, ValueView input, std::size_t& matches,
                                  std::optional<Variant>& matched_value) const {
    if constexpr (I < std::variant_size_v<Variant>) {
      if (matches >= 2) {
        return;
      }
      detail::DecodeContext trial;
      trial.tokens = context.tokens;
      trial.schema = context.schema;
      trial.current_schema = context.current_schema;
      trial.options = context.options;
      std::variant_alternative_t<I, Variant> candidate{};
      if (decode_value(trial, input, candidate)) {
        ++matches;
        if (matches == 1) {
          matched_value.emplace(std::in_place_index<I>, std::move(candidate));
        }
      }
      decode_variant_one_of_step<I + 1>(context, input, matches, matched_value);
    }
  }

  template <class Variant>
  bool decode_variant_one_of(detail::DecodeContext& context, ValueView input, Variant& output) const {
    std::size_t matches = 0;
    std::optional<Variant> matched_value;
    decode_variant_one_of_step<0>(context, input, matches, matched_value);
    if (matches == 1) {
      output = std::move(*matched_value);
      return true;
    }
    return context.report(
        oascpp::schema::SchemaError::composition_one_of,
        matches == 0 ? "value did not match any variant alternative" : "value matched multiple variant alternatives",
        input);
  }

  using Decoder = std::function<bool(const Bindings&, detail::DecodeContext&, ValueView, void*)>;
  using Verifier = std::function<Result<void>(const Bindings&, std::vector<std::type_index>&)>;
  std::unordered_map<std::type_index, Decoder> decoders_;
  std::unordered_map<std::type_index, Decoder> custom_decoders_;
  std::unordered_map<std::type_index, Verifier> verifiers_;
};

}  // namespace oascpp

#define OASCPP_BIND(registry, type, ...) (registry).bind<type>(__VA_ARGS__)
