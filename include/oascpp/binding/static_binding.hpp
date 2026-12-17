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
#include <cstddef>
#include <oascpp/binding/codec.hpp>
#include <oascpp/binding/detail/decode_core.hpp>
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
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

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

template <class E, std::size_t N>
[[nodiscard]] constexpr bool enum_entries_have_empty_name(const std::array<EnumEntry<E>, N>& entries) noexcept {
  for (std::size_t index = 0; index < N; ++index) {
    if (entries[index].name.empty()) {
      return true;
    }
  }
  return false;
}

template <class E, std::size_t N>
[[nodiscard]] constexpr bool enum_entries_have_duplicate_name(const std::array<EnumEntry<E>, N>& entries) noexcept {
  for (std::size_t left = 0; left < N; ++left) {
    for (std::size_t right = left + 1; right < N; ++right) {
      if (entries[left].name == entries[right].name) {
        return true;
      }
    }
  }
  return false;
}

// Forward declaration: the visitor is recursive (structs contain members,
// vectors contain elements, variants contain alternatives), so the declaration
// must precede the helper definitions that call it.
template <class T>
bool static_decode_value(DecodeContext& context, ValueView input, T& output);

template <class Tuple>
constexpr bool static_fields_have_empty_name(const Tuple& fields) noexcept {
  return std::apply([](const auto&... field_values) { return ((field_values.name.empty()) || ...); }, fields);
}

template <std::size_t I, std::size_t J, class Tuple>
constexpr bool static_fields_have_duplicate_name_pair(const Tuple& fields) noexcept {
  constexpr std::size_t count = std::tuple_size_v<Tuple>;
  if constexpr (I + 1 >= count) {
    static_cast<void>(fields);
    return false;
  } else if constexpr (J >= count) {
    return static_fields_have_duplicate_name_pair<I + 1, I + 2>(fields);
  } else if (std::get<I>(fields).name == std::get<J>(fields).name) {
    return true;
  } else {
    return static_fields_have_duplicate_name_pair<I, J + 1>(fields);
  }
}

template <class Tuple>
constexpr bool static_fields_have_duplicate_name(const Tuple& fields) noexcept {
  if constexpr (std::tuple_size_v<Tuple> < 2) {
    static_cast<void>(fields);
    return false;
  } else {
    return static_fields_have_duplicate_name_pair<0, 1>(fields);
  }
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

  // Decode one alternative with the schema scope narrowed to the oneOf/anyOf
  // branch validation selected, so defaults come from the chosen branch.
  const auto decode_alt = [&](auto& alt) -> bool {
    const schema::SchemaId saved_schema = context.current_schema;
    const auto saved_overlay = context.schema_overlay;
    const schema::SchemaId branch_schema = narrow_variant_schema(context, input);
    if (branch_schema != schema::no_schema) {
      context.current_schema = branch_schema;
      clear_schema_overlay(context);
    }
    const bool decoded = static_decode_value(context, input, alt);
    context.current_schema = saved_schema;
    context.schema_overlay = saved_overlay;
    return decoded;
  };

  [[maybe_unused]] const auto try_default = [&]() -> bool {
    bool ok = false;
    std::apply(
        [&](const auto&... c) {
          const auto run_default = [&]([[maybe_unused]] const auto& item) {
            using CaseType = std::decay_t<decltype(item)>;
            if constexpr (is_variant_default<CaseType>) {
              using Alt = typename CaseType::type;
              Alt alt{};
              ok = decode_alt(alt);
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
  std::string_view tag;
  if (!disc.valid()) {
    // A discriminator omitted from the instance may still be resolved from its
    // schema-level `default` annotation.
    const ValueView default_disc = discriminator_default_value(context, prop);
    if (default_disc.valid() && default_disc.is_string()) {
      tag = default_disc.as_string();
    } else if constexpr (has_default) {
      return try_default();
    } else {
      context.push_key(prop);
      context.report(CoreError::missing_field, "discriminator property is missing", disc);
      context.pop_back();
      return false;
    }
  } else if (!disc.is_string()) {
    context.push_key(prop);
    context.report(oascpp::schema::SchemaError::type_mismatch, "discriminator property must be a string", disc,
                   "string");
    context.pop_back();
    return false;
  } else {
    tag = disc.as_string();
  }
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
            ok = decode_alt(alt);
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
  trial.schema_overlay = context.schema_overlay;
  trial.options = context.options;
  trial.depth = context.depth;
  trial.active_defaults = context.active_defaults;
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

template <std::size_t I, class Variant>
bool static_decode_variant_index_step(DecodeContext& trial, ValueView input, std::size_t target,
                                      std::optional<Variant>& matched_value) {
  if constexpr (I < std::variant_size_v<Variant>) {
    if (I == target) {
      std::variant_alternative_t<I, Variant> candidate{};
      if (!static_decode_value(trial, input, candidate)) {
        return false;
      }
      matched_value.emplace(std::in_place_index<I>, std::move(candidate));
      return true;
    }
    return static_decode_variant_index_step<I + 1>(trial, input, target, matched_value);
  } else {
    return false;
  }
}

// Unregistered static variants use oneOf semantics: exactly one alternative
// must decode successfully. Zero or multiple matches are reported as a single
// composition_one_of diagnostic rather than exposing all trial errors.
template <class Variant>
bool static_decode_variant_one_of(DecodeContext& context, ValueView input, Variant& output) {
  const schema::SchemaId saved_schema = context.current_schema;
  const auto saved_overlay = context.schema_overlay;
  const schema::CompositionBranchMatch branch_match =
      (context.schema != nullptr && context.current_schema != schema::no_schema)
          ? schema::matching_composition_branch(*context.schema, context.current_schema, input)
          : schema::CompositionBranchMatch{};
  if (branch_match.schema != schema::no_schema) {
    context.current_schema = branch_match.schema;
    clear_schema_overlay(context);
  }
  std::size_t matches = 0;
  std::optional<Variant> matched_value;
  if constexpr (std::variant_size_v<Variant> > 0) {
    static_decode_variant_one_of_step<0>(context, input, matches, matched_value);
  }
  if (matches == 1) {
    context.current_schema = saved_schema;
    context.schema_overlay = saved_overlay;
    output = std::move(*matched_value);
    return true;
  }
  if (matches > 1 && branch_match.schema != schema::no_schema &&
      branch_match.branch_count == std::variant_size_v<Variant>) {
    DecodeContext trial;
    trial.tokens = context.tokens;
    trial.schema = context.schema;
    trial.current_schema = context.current_schema;
    trial.options = context.options;
    trial.depth = context.depth;
    trial.active_defaults = context.active_defaults;
    std::optional<Variant> tie_value;
    if (static_decode_variant_index_step<0>(trial, input, branch_match.index, tie_value)) {
      context.current_schema = saved_schema;
      context.schema_overlay = saved_overlay;
      output = std::move(*tie_value);
      return true;
    }
  }
  context.current_schema = saved_schema;
  context.schema_overlay = saved_overlay;
  return context.report(
      oascpp::schema::SchemaError::composition_one_of,
      matches == 0 ? "value did not match any variant alternative" : "value matched multiple variant alternatives",
      input);
}

struct StaticDecodePolicy {
  template <class T>
  DecodeOverrideResult decode_override(DecodeContext& context, ValueView input, T& output) const {
    if constexpr (has_static_custom_decode<T>) {
      Result<T> res = BindingTraits<T>::decode(input);
      if (!res) {
        context.report(res.error().code, res.error().message, input);
        return DecodeOverrideResult::failed;
      }
      output = std::move(res).value();
      return DecodeOverrideResult::matched;
    } else {
      static_cast<void>(context);
      static_cast<void>(input);
      static_cast<void>(output);
      return DecodeOverrideResult::none;
    }
  }

  template <class T>
  bool decode_complex(DecodeContext& context, ValueView input, T& output) const {
    if constexpr (has_static_custom_decode<T>) {
      static_cast<void>(context);
      static_cast<void>(input);
      static_cast<void>(output);
      return false;
    } else if constexpr (std::is_enum_v<T>) {
      static_assert(has_static_enum_entries<T>, "enum type requires BindingTraits<E>::entries() specialization");
      if (!input.is_string()) {
        return context.report(schema::SchemaError::type_mismatch, "expected a string for enum", input, "string");
      }
      const std::string_view text = input.as_string();
      constexpr auto entries = BindingTraits<T>::entries();
      for (const auto& entry : entries) {
        if (entry.name == text) {
          output = entry.value;
          return true;
        }
      }
      return context.report(schema::SchemaError::enum_mismatch, "unknown enum value", input);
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
        return context.report(schema::SchemaError::type_mismatch, "expected an object", input, "object");
      }
      constexpr auto fields = BindingTraits<T>::fields();
      static_assert(!static_fields_have_empty_name(fields), "BindingTraits::fields() contains an empty field name");
      static_assert(!static_fields_have_duplicate_name(fields),
                    "BindingTraits::fields() contains duplicate JSON field names");
      bool ok = true;
      std::apply(
          [&](const auto&... field_values) {
            ((ok = decode_bound_field(*this, context, input, output, field_values.name, field_values.member) && ok),
             ...);
          },
          fields);
      return ok;
    }
  }
};

template <class T>
bool static_decode_value(DecodeContext& context, ValueView input, T& output) {
  return decode_core<T>(StaticDecodePolicy{}, context, input, output);
}

template <class T, class Owner, class Member>
bool static_decode_member(DecodeContext& context, ValueView input, T& output,
                          const FieldDescriptor<Owner, Member>& field) {
  return decode_bound_field(StaticDecodePolicy{}, context, input, output, field.name, field.member);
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
  static_assert(std::is_default_constructible_v<T>, "bound type must be default-constructible");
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
  static_assert(std::is_default_constructible_v<T>, "bound type must be default-constructible");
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
#define OASCPP_STATIC_BIND(Type, ...)                                              \
  template <>                                                                      \
  struct oascpp::BindingTraits<Type> {                                             \
    static constexpr auto field_table = std::make_tuple(__VA_ARGS__);              \
    static constexpr auto fields() noexcept { return field_table; }                \
    static_assert(!oascpp::detail::static_fields_have_empty_name(field_table),     \
                  "OASCPP_STATIC_BIND field names must not be empty");             \
    static_assert(!oascpp::detail::static_fields_have_duplicate_name(field_table), \
                  "OASCPP_STATIC_BIND field names must be unique");                \
  }

/**
 * @brief Specialises BindingTraits<T> for a struct with no bound fields.
 * @note Kept separate because C++17 compilers warn under -Wpedantic when
 *       OASCPP_STATIC_BIND is invoked with no variadic arguments.
 */
#define OASCPP_STATIC_BIND_EMPTY(Type)                                             \
  template <>                                                                      \
  struct oascpp::BindingTraits<Type> {                                             \
    static constexpr auto field_table = std::make_tuple();                         \
    static constexpr auto fields() noexcept { return field_table; }                \
  }

/**
 * @brief Specialises BindingTraits<EnumType> with a constexpr name/value table.
 *
 * The generated std::array is searched linearly at decode time. Enum tables are
 * expected to be short, so this avoids a runtime map and keeps the table in
 * read-only constant storage.
 */
#define OASCPP_STATIC_ENUM(EnumType, ...)                                                       \
  template <>                                                                                   \
  struct oascpp::BindingTraits<EnumType> {                                                      \
    static constexpr auto entry_table = oascpp::detail::make_enum_array<EnumType>(__VA_ARGS__); \
    static_assert(!oascpp::detail::enum_entries_have_empty_name(entry_table),                   \
                  "OASCPP_STATIC_ENUM names must not be empty");                                \
    static_assert(!oascpp::detail::enum_entries_have_duplicate_name(entry_table),               \
                  "OASCPP_STATIC_ENUM names must be unique");                                   \
    static constexpr auto entries() noexcept { return entry_table; }                            \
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

// Optional third-party value codecs are opt-in: include
// <oascpp/binding/ext.hpp> or an individual ext/<library>.hpp header explicitly.
