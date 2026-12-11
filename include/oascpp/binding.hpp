#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <oascpp/error.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/inspect.hpp>
#include <oascpp/value.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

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

struct DecodeOptions {
  // When a compiled schema is supplied, fill missing object fields from the
  // schema's `default` annotation (if present) before reporting missing_field.
  bool apply_defaults = true;
};

namespace detail {

template <class T>
inline constexpr bool is_bound_optional = false;

template <class T>
inline constexpr bool is_bound_optional<std::optional<T>> = true;

template <class T>
inline constexpr bool is_bound_vector = false;

template <class T, class Allocator>
inline constexpr bool is_bound_vector<std::vector<T, Allocator>> = true;

template <class T>
inline constexpr bool is_bound_map = false;

template <class V, class Compare, class Allocator>
inline constexpr bool is_bound_map<std::map<std::string, V, Compare, Allocator>> = true;

template <class V, class Hash, class KeyEqual, class Allocator>
inline constexpr bool is_bound_map<std::unordered_map<std::string, V, Hash, KeyEqual, Allocator>> = true;

template <class T>
inline constexpr bool is_bound_variant = false;

template <class... Ts>
inline constexpr bool is_bound_variant<std::variant<Ts...>> = true;

template <class Alt, class Variant>
inline constexpr bool is_variant_alternative = false;

template <class Alt, class... Ts>
inline constexpr bool is_variant_alternative<Alt, std::variant<Ts...>> = (std::is_same_v<Alt, Ts> || ...);

struct DecodeContext {
  ErrorPath path;
  ValidationResult errors;
  const schema::CompiledSchema* schema = nullptr;
  schema::SchemaId current_schema = schema::no_schema;
  DecodeOptions options;

  bool report(ErrorCode code, std::string_view message, ValueView input, std::string_view expected = {}) {
    ValidationError error;
    error.code = code;
    error.instance_path = path;
    error.message = message;
    error.expected = expected;
    error.actual = input.valid() ? to_string(input.kind()) : std::string_view("missing");
    errors.add_error(std::move(error));
    return false;
  }
};

template <class T>
bool assign_integer(NumberView number, T& output) {
  if (!number.is_integer) {
    const double value = number.as_real;
    const double low = static_cast<double>(std::numeric_limits<T>::lowest());
    const double high_exclusive = std::ldexp(1.0, std::numeric_limits<T>::digits);
    if (!(value >= low && value < high_exclusive && std::trunc(value) == value)) {
      return false;
    }
    output = static_cast<T>(value);
    return true;
  }
  if (number.is_unsigned) {
    if (number.as_unsigned > static_cast<std::uintmax_t>(std::numeric_limits<T>::max())) {
      return false;
    }
    output = static_cast<T>(number.as_unsigned);
    return true;
  }
  if constexpr (std::is_signed_v<T>) {
    if (number.as_signed < std::numeric_limits<T>::lowest() || number.as_signed > std::numeric_limits<T>::max()) {
      return false;
    }
  } else {
    if (number.as_signed < 0 || static_cast<std::uintmax_t>(number.as_signed) > std::numeric_limits<T>::max()) {
      return false;
    }
  }
  output = static_cast<T>(number.as_signed);
  return true;
}

inline ValueView lookup_schema_default(const schema::CompiledSchema& schema, schema::SchemaId id) noexcept {
  constexpr int kMaxRefHops = 32;
  for (int hop = 0; hop < kMaxRefHops && schema.contains(id); ++hop) {
    const ValueView def = schema.keyword_value(id, "default");
    if (def.valid()) {
      return def;
    }
    const schema::SchemaNode& node = schema.node(id);
    if (node.ref != schema::no_schema) {
      id = node.ref;
    } else if (node.dynamic_ref != schema::no_schema) {
      id = node.dynamic_ref;
    } else {
      break;
    }
  }
  return ValueView();
}

}  // namespace detail

// Populate the registry at application startup. Const decodes can share it
// once registration is complete.
class Bindings {
 public:
  template <class T, class... Fields>
  Result<void> bind(Fields... fields) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    if (decoders_.find(typeid(T)) != decoders_.end() || custom_decoders_.find(typeid(T)) != custom_decoders_.end()) {
      return Error{ErrorCode::invalid_value, "C++ type is already registered"};
    }
    const auto decode = [fields...](const Bindings& bindings, detail::DecodeContext& context, ValueView input,
                                    void* destination) {
      auto& output = *static_cast<T*>(destination);
      static_cast<void>(output);
      bool ok = true;
      ((ok = bindings.decode_member(context, input, output, fields) && ok), ...);
      return ok;
    };
    decoders_.emplace(typeid(T), decode);
    return Result<void>{};
  }

  template <class E>
  Result<void> bind_enum(std::initializer_list<std::pair<std::string_view, E>> entries) {
    static_assert(!std::is_const_v<E> && !std::is_volatile_v<E> && !std::is_reference_v<E>,
                  "bound type must be an unqualified non-reference type");
    static_assert(std::is_enum_v<E>, "bind_enum requires an enum type");
    if (decoders_.find(typeid(E)) != decoders_.end() || custom_decoders_.find(typeid(E)) != custom_decoders_.end()) {
      return Error{ErrorCode::invalid_value, "C++ type is already registered"};
    }
    std::vector<std::pair<std::string, E>> table;
    table.reserve(entries.size());
    for (const auto& entry : entries) {
      table.emplace_back(std::string(entry.first), entry.second);
    }
    const auto decode = [table = std::move(table)](const Bindings&, detail::DecodeContext& context, ValueView input,
                                                   void* destination) {
      if (!input.is_string()) {
        return context.report(ErrorCode::type_mismatch, "expected a string for enum", input, "string");
      }
      const std::string_view text = input.as_string();
      for (const auto& entry : table) {
        if (entry.first == text) {
          *static_cast<E*>(destination) = entry.second;
          return true;
        }
      }
      return context.report(ErrorCode::enum_mismatch, "unknown enum value", input);
    };
    decoders_.emplace(typeid(E), decode);
    return Result<void>{};
  }

  template <class T, class Fn>
  Result<void> bind_custom(Fn&& decoder) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(!detail::is_bound_optional<T>, "bind_custom registers T directly, not std::optional<T>");
    if (custom_decoders_.find(typeid(T)) != custom_decoders_.end() || decoders_.find(typeid(T)) != decoders_.end()) {
      return Error{ErrorCode::invalid_value, "C++ type is already registered"};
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

  template <class Variant, class... Cases>
  Result<void> bind_variant(std::string_view discriminator_property, Cases... cases) {
    static_assert(!std::is_const_v<Variant> && !std::is_volatile_v<Variant> && !std::is_reference_v<Variant>,
                  "bound type must be an unqualified non-reference type");
    static_assert(detail::is_bound_variant<Variant>, "bind_variant requires a std::variant type");
    static_assert(sizeof...(Cases) > 0, "bind_variant requires at least one variant_case");
    static_assert((detail::is_variant_alternative<typename Cases::type, Variant> && ...),
                  "variant_case type must be an alternative of Variant");
    if (decoders_.find(typeid(Variant)) != decoders_.end() ||
        custom_decoders_.find(typeid(Variant)) != custom_decoders_.end()) {
      return Error{ErrorCode::invalid_value, "C++ type is already registered"};
    }
    std::vector<std::string_view> seen_tags;
    seen_tags.reserve(sizeof...(Cases));
    bool duplicate_tag = false;
    const auto check_tag = [&](std::string_view tag) {
      for (std::string_view prev : seen_tags) {
        if (prev == tag) {
          duplicate_tag = true;
          return;
        }
      }
      seen_tags.push_back(tag);
    };
    (check_tag(cases.tag), ...);
    if (duplicate_tag) {
      return Error{ErrorCode::invalid_value, "duplicate discriminator tag"};
    }
    const auto decode = [prop = std::string(discriminator_property), cases...](
                            const Bindings& bindings, detail::DecodeContext& context, ValueView input,
                            void* destination) {
      if (!input.is_object()) {
        return context.report(ErrorCode::type_mismatch, "expected an object", input, "object");
      }
      const ValueView disc = input.find(prop);
      if (!disc.valid()) {
        context.path.push_key(prop);
        context.report(ErrorCode::missing_field, "discriminator property is missing", disc);
        context.path.pop_back();
        return false;
      }
      if (!disc.is_string()) {
        context.path.push_key(prop);
        context.report(ErrorCode::type_mismatch, "discriminator property must be a string", disc, "string");
        context.path.pop_back();
        return false;
      }
      const std::string_view tag = disc.as_string();
      bool ok = false;
      const auto try_case = [&](const auto& c) -> bool {
        if (tag != c.tag) {
          return false;
        }
        using Alt = typename std::decay_t<decltype(c)>::type;
        Alt alt{};
        ok = bindings.decode_value(context, input, alt);
        if (ok) {
          static_cast<Variant*>(destination)->template emplace<Alt>(std::move(alt));
        }
        return true;
      };
      const bool matched = (try_case(cases) || ...);
      if (!matched) {
        context.path.push_key(prop);
        context.report(ErrorCode::enum_mismatch, "unknown discriminator value", disc);
        context.path.pop_back();
        return false;
      }
      return ok;
    };
    decoders_.emplace(typeid(Variant), decode);
    return Result<void>{};
  }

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
  template <class T, class Owner, class Member>
  bool decode_member(detail::DecodeContext& context, ValueView input, T& output,
                     const BoundField<Owner, Member>& field) const {
    context.path.push_key(field.name);
    const schema::SchemaId saved_schema = context.current_schema;
    ValueView member_view = input.find(field.name);
    if (context.schema != nullptr && saved_schema != schema::no_schema) {
      const std::vector<schema::SchemaId> candidates =
          schema::property_schemas(*context.schema, saved_schema, field.name);
      context.current_schema = candidates.empty() ? schema::no_schema : candidates.front();
      if (!member_view.valid() && context.options.apply_defaults) {
        for (const schema::SchemaId cand : candidates) {
          const ValueView def = detail::lookup_schema_default(*context.schema, cand);
          if (def.valid()) {
            member_view = def;
            break;
          }
        }
      }
    }
    const bool ok = decode_value(context, member_view, output.*field.member);
    context.current_schema = saved_schema;
    context.path.pop_back();
    return ok;
  }

  template <class T>
  bool decode_value(detail::DecodeContext& context, ValueView input, T& output) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    if (!input.valid() && !detail::is_bound_optional<T>) {
      return context.report(ErrorCode::missing_field, "value needed by the C++ binding is missing", input);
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
          return context.report(ErrorCode::type_mismatch, "expected a boolean", input, "boolean");
        }
        output = input.as_boolean();
        return true;
      } else if constexpr (std::is_integral_v<T>) {
        if (!input.is_number()) {
          return context.report(ErrorCode::type_mismatch, "expected an integer", input, "integer");
        }
        if (!detail::assign_integer(input.as_number(), output)) {
          return context.report(ErrorCode::invalid_value, "value cannot be represented as the C++ integer type", input,
                                "integer in range");
        }
        return true;
      } else if constexpr (std::is_floating_point_v<T>) {
        if (!input.is_number()) {
          return context.report(ErrorCode::type_mismatch, "expected a number", input, "number");
        }
        const double value = input.as_double();
        if (!std::isfinite(value) || value < std::numeric_limits<T>::lowest() ||
            value > std::numeric_limits<T>::max()) {
          return context.report(ErrorCode::invalid_value, "value is outside the C++ floating-point range", input,
                                "finite number in range");
        }
        output = static_cast<T>(value);
        return true;
      } else if constexpr (std::is_same_v<T, std::string>) {
        if (!input.is_string()) {
          return context.report(ErrorCode::type_mismatch, "expected a string", input, "string");
        }
        output = input.as_string();
        return true;
      } else if constexpr (detail::is_bound_vector<T>) {
        if (!input.is_array()) {
          return context.report(ErrorCode::type_mismatch, "expected an array", input, "array");
        }
        output.clear();
        output.reserve(input.size());
        bool ok = true;
        const schema::SchemaId saved_schema = context.current_schema;
        std::size_t index = 0;
        for (ValueView child : input) {
          if (context.schema != nullptr && saved_schema != schema::no_schema) {
            const std::vector<schema::SchemaId> candidates = schema::item_schemas(*context.schema, saved_schema, index);
            context.current_schema = candidates.empty() ? schema::no_schema : candidates.front();
          }
          context.path.push_index(index++);
          typename T::value_type element{};
          if (decode_value(context, child, element)) {
            output.push_back(std::move(element));
          } else {
            ok = false;
          }
          context.path.pop_back();
          context.current_schema = saved_schema;
        }
        return ok;
      } else if constexpr (detail::is_bound_map<T>) {
        if (!input.is_object()) {
          return context.report(ErrorCode::type_mismatch, "expected an object", input, "object");
        }
        output.clear();
        bool ok = true;
        const schema::SchemaId saved_schema = context.current_schema;
        for (ValueView member : input) {
          if (context.schema != nullptr && saved_schema != schema::no_schema) {
            const std::vector<schema::SchemaId> candidates =
                schema::property_schemas(*context.schema, saved_schema, member.key());
            context.current_schema = candidates.empty() ? schema::no_schema : candidates.front();
          }
          context.path.push_key(member.key());
          typename T::mapped_type val{};
          if (decode_value(context, member, val)) {
            output.insert_or_assign(std::string(member.key()), std::move(val));
          } else {
            ok = false;
          }
          context.path.pop_back();
          context.current_schema = saved_schema;
        }
        return ok;
      } else if constexpr (std::is_enum_v<T>) {
        const auto decoder = decoders_.find(typeid(T));
        if (decoder == decoders_.end()) {
          return context.report(ErrorCode::binding_not_registered, "C++ enum type has no registered binding", input);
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
          return context.report(ErrorCode::binding_not_registered, "C++ type has no registered object binding", input);
        }
        if (!input.is_object()) {
          return context.report(ErrorCode::type_mismatch, "expected an object", input, "object");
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
      trial.path = context.path;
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
    return context.report(ErrorCode::composition_one_of,
                          matches == 0 ? "value did not match any variant alternative"
                                       : "value matched multiple variant alternatives",
                          input);
  }

  using Decoder = std::function<bool(const Bindings&, detail::DecodeContext&, ValueView, void*)>;
  std::unordered_map<std::type_index, Decoder> decoders_;
  std::unordered_map<std::type_index, Decoder> custom_decoders_;
};

}  // namespace oascpp

#define OASCPP_BIND(registry, type, ...) (registry).bind<type>(__VA_ARGS__)
