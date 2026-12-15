/**
 * @file static_binding.hpp
 * @brief Compile-time bindings via BindingTraits<T>, without runtime registration or RTTI.
 *
 * Design notes
 * ------------
 * This header implements the zero-registration binding path. Mapping metadata
 * lives in `BindingTraits<T>` specializations produced by the `OASCPP_STATIC_*`
 * macros. The metadata is a `constexpr` tuple or array, so the decoder can
 * walk it with `std::apply` and compile-time folds rather than runtime maps.
 *
 * Include this header directly for `-fno-rtti` builds. It never includes
 * `bindings.hpp`, `<typeindex>`, or `Bindings`. The umbrella header
 * `<oascpp/binding.hpp>` includes both paths and is therefore not suitable
 * when RTTI is disabled.
 *
 * The decoder is a recursive, type-driven visitor:
 *
 *   static_decode_value<T>(context, input, output)
 *
 * It is instantiated once per target type. `if constexpr` selects exactly one
 * branch for `T`: optional, custom decode, primitive, container, enum, variant,
 * or struct. Branches that do not apply to `T` are discarded by the compiler.
 * As a result, there is no virtual dispatch, no runtime type tag, and no
 * per-decode registry lookup on this path.
 *
 * Struct decoding is the most important case. `BindingTraits<T>::fields()`
 * returns a tuple of `FieldDescriptor` values. `static_decode_member()` uses
 * each descriptor's pointer-to-member (`output.*field.member`) to write
 * directly into the destination object. The C++ field descriptor, not the
 * schema, decides which JSON member is read. The compiled schema is consulted
 * only for nested child schemas and `default` fallback.
 *
 * Variants have two strategies:
 *   - a compile-time discriminator table when `OASCPP_STATIC_VARIANT` is used;
 *   - `oneOf` semantics (try each alternative, require exactly one match)
 *     otherwise.
 *
 * All failures are accumulated in `DecodeContext::errors`. No exception is
 * thrown from the decode path. Compile-time misuse is caught earlier with
 * `static_assert`, such as missing field traits or duplicate variant tags.
 */

#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <oascpp/binding/detail/decode_helpers.hpp>
#include <oascpp/binding/detail/standard_types.hpp>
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
#include <utility>
#include <variant>
#include <vector>

namespace oascpp {

/**
 * @brief Compile-time decoder descriptor for T.
 * @note Specialise with OASCPP_STATIC_BIND / OASCPP_STATIC_ENUM /
 *       OASCPP_STATIC_VARIANT, or provide a static decode(ValueView) -> Result<T>.
 *
 * An empty primary template is intentional. The decoder detects which members
 * exist using SFINAE traits below. If none of `decode()`, `fields()`,
 * `entries()`, or the variant pair is present, the decoder emits a targeted
 * static_assert instead of attempting a runtime lookup.
 */
template <class T, class Enable = void>
struct BindingTraits {};

namespace detail {

// The following detection idioms ask the compiler whether a BindingTraits<T>
// specialization exposes a particular capability. They never instantiate a
// decoder; they only select the right `if constexpr` branch later.
template <class T, class = void>
struct has_static_custom_decode_impl : std::false_type {};

template <class T>
struct has_static_custom_decode_impl<
    T, std::enable_if_t<std::is_same_v<decltype(BindingTraits<T>::decode(std::declval<ValueView>())), Result<T>>>>
    : std::true_type {};

template <class T>
inline constexpr bool has_static_custom_decode = has_static_custom_decode_impl<T>::value;

// Presence of fields() marks a struct binding. The decoder expects a tuple of
// FieldDescriptor values produced by OASCPP_STATIC_BIND.
template <class T, class = void>
struct has_static_fields_impl : std::false_type {};

template <class T>
struct has_static_fields_impl<T, std::void_t<decltype(BindingTraits<T>::fields())>> : std::true_type {};

template <class T>
inline constexpr bool has_static_fields = has_static_fields_impl<T>::value;

// Presence of entries() marks an enum binding. The result must be a constexpr
// array of EnumEntry<E>, built by OASCPP_STATIC_ENUM.
template <class T, class = void>
struct has_static_enum_entries_impl : std::false_type {};

template <class T>
struct has_static_enum_entries_impl<T, std::void_t<decltype(BindingTraits<T>::entries())>> : std::true_type {};

template <class T>
inline constexpr bool has_static_enum_entries = has_static_enum_entries_impl<T>::value;

// A discriminated static variant is identified by both a `discriminator`
// string and a `cases()` tuple. Requiring both avoids treating a generic
// BindingTraits specialization as a variant by mistake.
template <class T, class = void>
struct has_static_variant_impl : std::false_type {};

template <class T>
struct has_static_variant_impl<
    T, std::enable_if_t<std::is_convertible_v<decltype(BindingTraits<T>::discriminator), std::string_view>,
                        std::void_t<decltype(BindingTraits<T>::cases())>>> : std::true_type {};

template <class T>
inline constexpr bool has_static_variant = has_static_variant_impl<T>::value;

// Builds the compile-time name/value table used by OASCPP_STATIC_ENUM. The
// static_assert gives a clearer diagnostic than a later conversion error if a
// caller passes the wrong descriptor factory.
template <class E, class... Entries>
[[nodiscard]] constexpr std::array<EnumEntry<E>, sizeof...(Entries)> make_enum_array(Entries... entries) noexcept {
  static_assert((std::is_same_v<Entries, EnumEntry<E>> && ...),
                "OASCPP_STATIC_ENUM entries must be oascpp::enum_entry<E>(...)");
  return {{entries...}};
}

// Forward declaration: the visitor is recursive (structs contain members,
// vectors contain elements, variants contain alternatives), so the declaration
// must precede the helper definitions that call it.
template <class T>
bool static_decode_value(DecodeContext& context, ValueView input, T& output);

/**
 * Decode one struct field in the static path.
 *
 * `field.member` is a C++ pointer-to-member. Applying it to `output` yields a
 * writable reference to exactly that member; this is how the decoder writes
 * into the destination object without reflection or an offset table.
 *
 * The compiled schema is only involved when the member needs nested schema
 * information or when a missing field may be filled from a `default`. Primitive
 * fields avoid that work entirely through `needs_child_schema<Member>`.
 */
template <class T, class Owner, class Member>
bool static_decode_member(DecodeContext& context, ValueView input, T& output,
                          const FieldDescriptor<Owner, Member>& field) {
  context.push_key(field.name);
  const schema::SchemaId saved_schema = context.current_schema;
  ValueView member_view = input.find(field.name);
  const bool want_default = !member_view.valid() && context.options.apply_defaults;
  if (context.schema != nullptr && saved_schema != schema::no_schema && (want_default || needs_child_schema<Member>)) {
    schema::SchemaId direct = schema::no_schema;
    if (schema::try_direct_property_schema(*context.schema, saved_schema, field.name, direct)) {
      context.current_schema = direct;
      if (want_default && direct != schema::no_schema) {
        const ValueView def = lookup_schema_default(*context.schema, direct);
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
          const ValueView def = lookup_schema_default(*context.schema, cand);
          if (def.valid()) {
            member_view = def;
            break;
          }
        }
      }
    }
  }
  // `output.*field.member` is the actual write destination. For example, for
  // field("x", &Point::x) and a Point& output, this expression is output.x.
  const bool ok = static_decode_value(context, member_view, output.*field.member);

  // Restore traversal state so sibling fields are decoded with the parent's
  // schema and path depth.
  context.current_schema = saved_schema;
  context.pop_back();
  return ok;
}

// Compile-time duplicate-tag check for static variant cases. It is implemented
// with constexpr recursion over index pairs so the error is reported while
// compiling the OASCPP_STATIC_VARIANT specialization, not on the first request
// that happens to use a duplicated tag.
template <std::size_t I, std::size_t J, class Tuple>
constexpr bool has_duplicate_static_variant_tags_pair(const Tuple& cases_tuple) noexcept {
  constexpr std::size_t N = std::tuple_size_v<Tuple>;
  if constexpr (I + 1 >= N) {
    static_cast<void>(cases_tuple);
    return false;
  } else if constexpr (J >= N) {
    return has_duplicate_static_variant_tags_pair<I + 1, I + 2>(cases_tuple);
  } else {
    using CI = std::decay_t<std::tuple_element_t<I, Tuple>>;
    using CJ = std::decay_t<std::tuple_element_t<J, Tuple>>;
    if constexpr (is_static_variant_case<CI> && is_static_variant_case<CJ>) {
      if (std::get<I>(cases_tuple).tag == std::get<J>(cases_tuple).tag) {
        return true;
      }
    }
    return has_duplicate_static_variant_tags_pair<I, J + 1>(cases_tuple);
  }
}

template <class... Cases>
constexpr bool has_duplicate_static_variant_tags(const std::tuple<Cases...>& cases_tuple) noexcept {
  if constexpr (sizeof...(Cases) < 2) {
    static_cast<void>(cases_tuple);
    return false;
  } else {
    return has_duplicate_static_variant_tags_pair<0, 1>(cases_tuple);
  }
}

/**
 * Decode a discriminated std::variant from a constexpr case table.
 *
 * The static_asserts validate the table itself at compile time. At runtime the
 * function requires an object, reads the discriminator property, and matches
 * its string tag against `variant_case<Alt>` entries. The matching alternative
 * is decoded into a temporary and then emplaced into `output`.
 *
 * `variant_default<Alt>` is a fallback for a missing or unknown tag. It is not
 * a fallback for a case whose tag matched but whose nested decode failed; that
 * distinction keeps discriminator semantics deterministic.
 */
template <class Variant, class... Cases>
bool static_decode_variant_discriminated(DecodeContext& context, ValueView input, Variant& output,
                                         std::string_view prop, const std::tuple<Cases...>& cases_tuple) {
  static_assert(sizeof...(Cases) > 0,
                "BindingTraits<Variant>::cases() requires at least one variant_case or variant_default");
  static_assert(((is_static_variant_case<Cases> || is_variant_default<Cases>) && ...),
                "BindingTraits<Variant>::cases() elements must be variant_case or variant_default");
  static_assert(((is_variant_default<Cases> ? 1 : 0) + ...) <= 1,
                "BindingTraits<Variant>::cases() accepts at most one variant_default");
  static_assert((is_variant_alternative<typename Cases::type, Variant> && ...),
                "variant_case / variant_default type must be an alternative of Variant");

  constexpr bool has_default = (is_variant_default<Cases> || ...);
  if (!input.is_object()) {
    return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an object", input, "object");
  }

  [[maybe_unused]] const auto try_default = [&]() -> bool {
    bool ok = false;
    std::apply(
        [&](const auto&... c) {
          const auto run_default = [&]([[maybe_unused]] const auto& item) {
            using CaseType = std::decay_t<decltype(item)>;
            if constexpr (is_variant_default<CaseType>) {
              using Alt = typename CaseType::type;
              Alt alt{};
              ok = static_decode_value(context, input, alt);
              if (ok) {
                output.template emplace<Alt>(std::move(alt));
              }
            }
          };
          (run_default(c), ...);
        },
        cases_tuple);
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
          if constexpr (is_static_variant_case<CaseType>) {
            if (tag != item.tag) {
              return false;
            }
            using Alt = typename CaseType::type;
            Alt alt{};
            ok = static_decode_value(context, input, alt);
            if (ok) {
              output.template emplace<Alt>(std::move(alt));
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
      cases_tuple);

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
}

// One trial in the static oneOf path. Each alternative is decoded into a
// temporary with a fresh DecodeContext so failed attempts do not leak
// diagnostics. Only the value of the unique successful attempt is retained.
// The recursion stops once two matches are found because the result is already
// known to be ambiguous.
template <std::size_t I, class Variant>
void static_decode_variant_one_of_step(const DecodeContext& context, ValueView input, std::size_t& matches,
                                       std::optional<Variant>& matched_value) {
  if (matches >= 2) {
    return;
  }
  DecodeContext trial;
  trial.tokens = context.tokens;
  trial.schema = context.schema;
  trial.current_schema = context.current_schema;
  trial.options = context.options;
  std::variant_alternative_t<I, Variant> candidate{};
  if (static_decode_value(trial, input, candidate)) {
    ++matches;
    if (matches == 1) {
      matched_value.emplace(std::in_place_index<I>, std::move(candidate));
    }
  }
  if constexpr (I + 1 < std::variant_size_v<Variant>) {
    static_decode_variant_one_of_step<I + 1>(context, input, matches, matched_value);
  }
}

// Unregistered static variants use oneOf semantics: exactly one alternative
// must decode successfully. Zero or multiple matches are reported as a single
// composition_one_of diagnostic rather than exposing all trial errors.
template <class Variant>
bool static_decode_variant_one_of(DecodeContext& context, ValueView input, Variant& output) {
  std::size_t matches = 0;
  std::optional<Variant> matched_value;
  if constexpr (std::variant_size_v<Variant> > 0) {
    static_decode_variant_one_of_step<0>(context, input, matches, matched_value);
  }
  if (matches == 1) {
    output = std::move(*matched_value);
    return true;
  }
  return context.report(
      oascpp::schema::SchemaError::composition_one_of,
      matches == 0 ? "value did not match any variant alternative" : "value matched multiple variant alternatives",
      input);
}

/**
 * The central type-driven decoder for the static binding path.
 *
 * The function receives an lvalue reference to an already default-constructed
 * `output`. Every branch writes into that object and returns true on success.
 * On failure it returns false after recording one or more diagnostics in the
 * shared DecodeContext. It never throws.
 *
 * The long `if constexpr` chain is not a runtime switch. For a given `T`, only
 * one branch is compiled. This is what removes registry lookups, type tags, and
 * virtual dispatch from the static path. The order of branches encodes a few
 * important rules:
 *
 *   - optional handles missing/null before the generic missing-value check;
 *   - a user-provided BindingTraits<T>::decode overrides built-in behavior;
 *   - primitives are checked against both the ValueView type and the C++ range;
 *   - containers recurse with schema child context when their element type can
 *     actually use it;
 *   - struct decoding expands BindingTraits<T>::fields() at compile time.
 */
template <class T>
bool static_decode_value(DecodeContext& context, ValueView input, T& output) {
  static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                "bound type must be an unqualified non-reference type");
  if (!input.valid() && !is_bound_optional<T>) {
    return context.report(CoreError::missing_field, "value needed by the C++ binding is missing", input);
  }
  if constexpr (is_bound_optional<T>) {
    if (!input.valid() || input.is_null()) {
      output.reset();
      return true;
    }
    return static_decode_value(context, input, output.emplace());
  } else if constexpr (has_static_custom_decode<T>) {
    Result<T> res = BindingTraits<T>::decode(input);
    if (!res) {
      return context.report(res.error().code, res.error().message, input);
    }
    output = std::move(res).value();
    return true;
  } else if constexpr (is_bound_filesystem_path<T>) {
    return decode_bound_filesystem_path(context, input, output);
  } else if constexpr (is_bound_chrono_duration<T>) {
    return decode_bound_duration(context, input, output);
  } else if constexpr (is_bound_system_time_point<T>) {
    return decode_bound_system_time_point(context, input, output);
  } else if constexpr (std::is_same_v<T, bool>) {
    if (!input.is_boolean()) {
      return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a boolean", input, "boolean");
    }
    output = input.as_boolean();
    return true;
  } else if constexpr (std::is_integral_v<T>) {
    if (!input.is_number()) {
      return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an integer", input, "integer");
    }
    if (!assign_integer(input.as_number(), output)) {
      return context.report(CoreError::invalid_value, "value cannot be represented as the C++ integer type", input,
                            "integer in range");
    }
    return true;
  } else if constexpr (std::is_floating_point_v<T>) {
    if (!input.is_number()) {
      return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a number", input, "number");
    }
    const double value = input.as_double();
    if (!std::isfinite(value) || value < std::numeric_limits<T>::lowest() || value > std::numeric_limits<T>::max()) {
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
  } else if constexpr (is_bound_vector<T>) {
    if (!input.is_array()) {
      return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an array", input, "array");
    }
    output.clear();
    output.reserve(input.size());
    bool ok = true;
    const schema::SchemaId saved_schema = context.current_schema;
    std::size_t index = 0;
    for (ValueView child : input) {
      if constexpr (needs_child_schema<typename T::value_type>) {
        if (context.schema != nullptr && saved_schema != schema::no_schema) {
          schema::SchemaId direct = schema::no_schema;
          if (schema::try_direct_item_schema(*context.schema, saved_schema, index, direct)) {
            context.current_schema = direct;
          } else {
            const std::vector<schema::SchemaId> candidates = schema::item_schemas(*context.schema, saved_schema, index);
            context.current_schema = candidates.empty() ? schema::no_schema : candidates.front();
          }
        }
      }
      context.push_index(index++);
      typename T::value_type element{};
      if (static_decode_value(context, child, element)) {
        output.push_back(std::move(element));
      } else {
        ok = false;
      }
      context.pop_back();
      context.current_schema = saved_schema;
    }
    return ok;
  } else if constexpr (is_bound_map<T>) {
    if (!input.is_object()) {
      return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an object", input, "object");
    }
    output.clear();
    bool ok = true;
    const schema::SchemaId saved_schema = context.current_schema;
    for (ValueView member : input) {
      if constexpr (needs_child_schema<typename T::mapped_type>) {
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
      if (static_decode_value(context, member, val)) {
        output.insert_or_assign(std::string(member.key()), std::move(val));
      } else {
        ok = false;
      }
      context.pop_back();
      context.current_schema = saved_schema;
    }
    return ok;
  } else if constexpr (std::is_enum_v<T>) {
    static_assert(has_static_enum_entries<T>, "enum type requires BindingTraits<E>::entries() specialization");
    if (!input.is_string()) {
      return context.report(oascpp::schema::SchemaError::type_mismatch, "expected a string for enum", input, "string");
    }
    const std::string_view text = input.as_string();
    constexpr auto entries = BindingTraits<T>::entries();
    for (const auto& entry : entries) {
      if (entry.name == text) {
        output = entry.value;
        return true;
      }
    }
    return context.report(oascpp::schema::SchemaError::enum_mismatch, "unknown enum value", input);
  } else if constexpr (is_bound_variant<T>) {
    if constexpr (has_static_variant<T>) {
      constexpr std::string_view prop = BindingTraits<T>::discriminator;
      constexpr auto cases_tuple = BindingTraits<T>::cases();
      static_assert(!has_duplicate_static_variant_tags(cases_tuple),
                    "duplicate discriminator tag in BindingTraits::cases()");
      return static_decode_variant_discriminated(context, input, output, prop, cases_tuple);
    } else {
      return static_decode_variant_one_of(context, input, output);
    }
  } else {
    static_assert(std::is_class_v<T>, "Unsupported oascpp binding type");
    static_assert(has_static_fields<T>,
                  "struct type requires BindingTraits<T>::fields() specialization (use OASCPP_STATIC_BIND)");
    if (!input.is_object()) {
      return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an object", input, "object");
    }
    constexpr auto fields = BindingTraits<T>::fields();
    bool ok = true;
    std::apply([&](const auto&... f) { ((ok = static_decode_member(context, input, output, f) && ok), ...); }, fields);
    return ok;
  }
}

}  // namespace detail

/**
 * @brief Decodes @p input into T using BindingTraits<T>.
 *
 * This public entry point creates the per-call DecodeContext and destination
 * object, then delegates to the recursive visitor. No compiled schema is
 * attached, so schema defaults are unavailable in this overload.
 */
template <class T>
[[nodiscard]] DecodeResult<T> decode(ValueView input) {
  static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                "bound type must be an unqualified non-reference type");
  detail::DecodeContext context;
  T output{};
  if (detail::static_decode_value(context, input, output)) {
    return DecodeResult<T>::from_value(std::move(output));
  }
  return DecodeResult<T>::from_diagnostics(std::move(context.errors));
}

/**
 * @brief Decodes @p input with schema-guided child lookups and default fallback.
 * @param input Value to decode.
 * @param schema Compiled schema used for child properties and defaults.
 * @param entry Schema node to start from.
 * @param options Decode options, including apply_defaults.
 *
 * This overload is used by OpenAPI `Target::decode<T>()` when no runtime
 * Bindings object is supplied. The schema is not a replacement for
 * BindingTraits<T>: it is an auxiliary source of nested subschemas and default
 * annotations. Field selection still comes from the C++ descriptors.
 */
template <class T>
[[nodiscard]] DecodeResult<T> decode(ValueView input, const schema::CompiledSchema& schema, schema::SchemaId entry,
                                     DecodeOptions options = {}) {
  static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                "bound type must be an unqualified non-reference type");
  detail::DecodeContext context;
  context.schema = &schema;
  context.current_schema = entry;
  context.options = options;
  T output{};
  if (detail::static_decode_value(context, input, output)) {
    return DecodeResult<T>::from_value(std::move(output));
  }
  return DecodeResult<T>::from_diagnostics(std::move(context.errors));
}

}  // namespace oascpp

/**
 * @brief Specialises BindingTraits<Type> with constexpr member-field descriptors.
 *
 * The generated tuple is stored in the program image, not in a runtime
 * registry. Each descriptor pairs a JSON member name with a pointer-to-member,
 * so decoding a struct expands to direct writes such as `output.name = ...`.
 */
#define OASCPP_STATIC_BIND(Type, ...)                                                \
  template <>                                                                        \
  struct oascpp::BindingTraits<Type> {                                               \
    static constexpr auto fields() noexcept { return std::make_tuple(__VA_ARGS__); } \
  }

/**
 * @brief Specialises BindingTraits<EnumType> with a constexpr name/value table.
 *
 * The generated std::array is searched linearly at decode time. Enum tables are
 * expected to be short, so this avoids a runtime map and keeps the table in
 * read-only constant storage.
 */
#define OASCPP_STATIC_ENUM(EnumType, ...)                                                                       \
  template <>                                                                                                   \
  struct oascpp::BindingTraits<EnumType> {                                                                      \
    static constexpr auto entries() noexcept { return oascpp::detail::make_enum_array<EnumType>(__VA_ARGS__); } \
  }

/**
 * @brief Specialises BindingTraits<VariantType> for a discriminated variant.
 * @note DiscriminatorProp is the OpenAPI discriminator.propertyName; case tags
 *       are its mapping values, with at most one static_variant_case fallback.
 *
 * The generated metadata is consumed by static_decode_variant_discriminated().
 * Case validity and duplicate tags are checked at compile time via
 * static_assert, so an invalid discriminator table cannot be shipped.
 */
#define OASCPP_STATIC_VARIANT(VariantType, DiscriminatorProp, ...)                  \
  template <>                                                                       \
  struct oascpp::BindingTraits<VariantType> {                                       \
    static constexpr std::string_view discriminator = DiscriminatorProp;            \
    static constexpr auto cases() noexcept { return std::make_tuple(__VA_ARGS__); } \
  }
