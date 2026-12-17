/**
 * @file bindings.hpp
 * @brief Runtime, type-erased binding registry for decoding ValueView into C++ types.
 *
 * Design notes
 * ------------
 * `Bindings` is the dynamic counterpart of the compile-time binding path in
 * `static_binding.hpp`. It is intended to be built once during application
 * startup and then treated as immutable. A fully populated `const Bindings&`
 * can be shared across decode calls and threads because decoding state lives
 * in a per-call `DecodeContext`, not in the registry.
 *
 * The registry is keyed by `std::type_index`. Each registration stores a
 * type-erased decoder with this shape:
 *
 *   bool(const Bindings&, DecodeContext&, ValueView input, void* destination)
 *
 * `destination` points to an already default-constructed object of the
 * registered type. The decoder casts it back to `T*` and writes members in
 * place. This indirection is the price paid for runtime composability: unlike
 * static bindings, types do not have to be known when the library is compiled,
 * and registrations can be assembled from separate application modules.
 *
 * Registration is deliberately split by shape:
 *   - bind<T>(fields...)      for structs;
 *   - bind_enum<E>(entries)   for enums;
 *   - bind_custom<T>(fn)      for domain types;
 *   - bind_variant<V>(cases)  for discriminated variants;
 *   - bind_inline_codec<T>()  for recursive small-value codecs;
 *   - bind_fixed_array<T>() / bind_fixed_matrix<T>() for fixed-size layouts.
 *
 * All registrations go into three maps:
 *   - `decoders_`        : object, enum, and discriminated-variant decoders;
 *   - `custom_decoders_` : user callbacks, inline codecs, and fixed layouts,
 *                          checked before built-in conversions;
 *   - `verifiers_`       : recursive registration checks for nested members.
 *
 * `decoders_` and `custom_decoders_` are separate so that a custom converter
 * always wins for its type while duplicate registration is still rejected.
 *
 * The class uses `std::type_index` and `std::function`, so this header requires
 * RTTI: compiling it with `-fno-rtti` stops at an `#error` right after
 * `#pragma once`. Include `<oascpp/binding/static_binding.hpp>` directly for
 * `-fno-rtti` builds. The umbrella header `<oascpp/binding.hpp>` includes both
 * paths and is therefore not suitable when RTTI is disabled.
 *
 * Errors are never thrown from decode. They are accumulated in the
 * `DecodeContext` as `ValidationResult` diagnostics with instance paths, and
 * are returned through `DecodeResult<T>`. Registration errors are returned as
 * `Result<void>` and use `CoreError` for invalid registrations and
 * `BindingError` for missing nested bindings.
 */

#pragma once

#if !defined(__cpp_rtti) && !defined(_CPPRTTI)
#error "oascpp/binding/bindings.hpp requires RTTI; include <oascpp/binding/static_binding.hpp> for -fno-rtti builds"
#endif

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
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

class Bindings;

namespace detail {

struct RuntimeDecodePolicy;

template <class T, class Codec>
bool decode_runtime_inline_codec(Codec& codec, const Bindings& bindings, DecodeContext& context, ValueView input,
                                 T& output);

template <class T, class Element, std::size_t N, class Assign>
bool decode_runtime_fixed_array(Assign& assign, const Bindings& bindings, DecodeContext& context, ValueView input,
                                T& output);

template <class T, class Element, std::size_t Rows, std::size_t Cols, class Assign>
bool decode_runtime_fixed_matrix(Assign& assign, FixedMatrixEncoding encoding, const Bindings& bindings,
                                 DecodeContext& context, ValueView input, T& output);

}  // namespace detail

/**
 * @brief Runtime registry of decoders, populated once at application startup.
 * @note A fully registered const Bindings instance is safe to share across decodes.
 */
class Bindings {
  friend struct detail::RuntimeDecodePolicy;

 public:
  /**
   * @brief Registers a struct with mapped member fields; rejects duplicate types.
   *
   * Fields are accepted by value and immediately converted into `OwnedField`
   * records. This is essential: public descriptors use `std::string_view`, which
   * may refer to temporaries at the call site. The registry must not retain
   * those views, so it copies each name into a `std::string`.
   *
   * Two type-erased closures are stored:
   *   - `decode`: writes an input object into the destination `T`;
   *   - `verify`: recursively checks that all nested member types are
   *     registered when `verify<T>()` is called.
   */
  template <class T, class... Fields>
  [[nodiscard]] Result<void> bind(Fields... fields) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(std::is_default_constructible_v<T>, "bound type must be default-constructible");
    if (decoders_.find(typeid(T)) != decoders_.end() || custom_decoders_.find(typeid(T)) != custom_decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    // Copy descriptor names before storing them in the long-lived registry.
    auto owned_fields = std::make_tuple(own_field(fields)...);
    bool has_empty_name = false;
    bool has_duplicate_name = false;
    std::vector<std::string_view> names;
    names.reserve(sizeof...(Fields));
    std::apply(
        [&](const auto&... f) {
          const auto record_name = [&](std::string_view name) {
            if (name.empty()) {
              has_empty_name = true;
            }
            for (const std::string_view previous : names) {
              if (previous == name) {
                has_duplicate_name = true;
              }
            }
            names.push_back(name);
          };
          (record_name(f.name), ...);
        },
        owned_fields);
    if (has_empty_name) {
      return Error{CoreError::invalid_value, "binding field names must not be empty"};
    }
    if (has_duplicate_name) {
      return Error{CoreError::invalid_value, "binding field names must be unique"};
    }

    // Type-erased decoder. `destination` is supplied by decode_value() and
    // always points to a default-constructed T. The fold visits every field;
    // `ok` accumulates failures so one object can report multiple diagnostics.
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
    // Startup verifier. `member_tag()` extracts the C++ member type from each
    // FieldDescriptor so verify_type() can walk nested structs, optionals,
    // containers, and enums. The comma fold visits every member even after a
    // failure, allowing verifiers to record/check all reachable types; the
    // first failing Result is retained in `res`.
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
    // Own the enum names. The public initializer_list uses string_view, whose
    // backing storage may not outlive this call.
    std::vector<std::pair<std::string, E>> table;
    table.reserve(entries.size());
    for (const auto& entry : entries) {
      if (entry.first.empty()) {
        return Error{CoreError::invalid_value, "enum entry names must not be empty"};
      }
      for (const auto& previous : table) {
        if (previous.first == entry.first) {
          return Error{CoreError::invalid_value, "enum entry names must be unique"};
        }
      }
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

  /**
   * @brief Registers a custom ValueView -> Result<T> decoder for a domain type.
   *
   * Custom decoders are checked before built-in conversions in decode_value(),
   * so they can override how a domain type is read from the arena. The callback
   * is stored in a shared_ptr so the type-erased closure remains copyable while
   * keeping stateful/mutable callables alive for the lifetime of the registry.
   */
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
   * @brief Registers a recursive inline value codec for a small stack value.
   *
   * The codec object must expose:
   *
   * @code
   * template <class Decoder>
   * bool decode(Decoder& decoder, ValueView input, T& output);
   * @endcode
   *
   * Unlike bind_custom(), the codec receives Decoder::decode<U>() and therefore
   * participates in the same recursive conversion, paths, and schema handling
   * as built-in bindings. T is restricted to a small, default-constructible,
   * trivially destructible value. The codec is opaque to verify(): nested
   * types it decodes are not checked by verify<T>().
   */
  template <class T, class Codec>
  [[nodiscard]] Result<void> bind_inline_codec(Codec&& codec) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(!detail::is_bound_optional<T>, "bind_inline_codec registers T directly, not std::optional<T>");
    static_assert(detail::is_inline_binding_value<T>,
                  "bind_inline_codec requires a small, default-constructible inline value with trivial destruction");
    if (custom_decoders_.find(typeid(T)) != custom_decoders_.end() || decoders_.find(typeid(T)) != decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    auto fn = std::make_shared<std::decay_t<Codec>>(std::forward<Codec>(codec));
    const auto decode = [fn = std::move(fn)](const Bindings& bindings, detail::DecodeContext& context, ValueView input,
                                             void* destination) {
      return detail::decode_runtime_inline_codec<T>(*fn, bindings, context, input, *static_cast<T*>(destination));
    };
    custom_decoders_.emplace(typeid(T), decode);
    return Result<void>{};
  }

  /** @brief Registers a fixed-size inline array codec for a small stack value. */
  template <class T, class Element, std::size_t N, class Assign>
  [[nodiscard]] Result<void> bind_fixed_array(Assign&& assign) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(!detail::is_bound_optional<T>, "bind_fixed_array registers T directly, not std::optional<T>");
    static_assert(detail::is_inline_binding_value<T>,
                  "bind_fixed_array requires a small, default-constructible inline value with trivial destruction");
    static_assert(detail::is_inline_binding_value<Element>,
                  "fixed-size binding elements must be small stack values with trivial destruction");
    static_assert(N > 0, "fixed-size binding arrays must contain at least one element");
    static_assert(N <= max_inline_binding_size / sizeof(Element),
                  "fixed-size binding scratch storage exceeds max_inline_binding_size");
    if (custom_decoders_.find(typeid(T)) != custom_decoders_.end() || decoders_.find(typeid(T)) != decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    auto fn = std::make_shared<std::decay_t<Assign>>(std::forward<Assign>(assign));
    const auto decode = [fn = std::move(fn)](const Bindings& bindings, detail::DecodeContext& context, ValueView input,
                                             void* destination) {
      return detail::decode_runtime_fixed_array<T, Element, N>(*fn, bindings, context, input,
                                                               *static_cast<T*>(destination));
    };
    const auto verify = [](const Bindings& bindings, std::vector<std::type_index>& visited) -> Result<void> {
      return bindings.verify_type<Element>(visited);
    };
    custom_decoders_.emplace(typeid(T), decode);
    verifiers_.emplace(typeid(T), verify);
    return Result<void>{};
  }

  /** @brief Registers a fixed-size matrix codec with the requested JSON layout. */
  template <class T, class Element, std::size_t Rows, std::size_t Cols, class Assign>
  [[nodiscard]] Result<void> bind_fixed_matrix(FixedMatrixEncoding encoding, Assign&& assign) {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(!detail::is_bound_optional<T>, "bind_fixed_matrix registers T directly, not std::optional<T>");
    static_assert(detail::is_inline_binding_value<T>,
                  "bind_fixed_matrix requires a small, default-constructible inline value with trivial destruction");
    static_assert(detail::is_inline_binding_value<Element>,
                  "fixed-size matrix elements must be small stack values with trivial destruction");
    static_assert(Rows > 0 && Cols > 0, "fixed-size matrices must have positive dimensions");
    static_assert(Rows * Cols <= max_inline_binding_size / sizeof(Element),
                  "fixed-size matrix scratch storage exceeds max_inline_binding_size");
    if (custom_decoders_.find(typeid(T)) != custom_decoders_.end() || decoders_.find(typeid(T)) != decoders_.end()) {
      return Error{CoreError::invalid_value, "C++ type is already registered"};
    }
    auto fn = std::make_shared<std::decay_t<Assign>>(std::forward<Assign>(assign));
    const auto decode = [fn = std::move(fn), encoding](const Bindings& bindings, detail::DecodeContext& context,
                                                       ValueView input, void* destination) {
      return detail::decode_runtime_fixed_matrix<T, Element, Rows, Cols>(*fn, encoding, bindings, context, input,
                                                                         *static_cast<T*>(destination));
    };
    const auto verify = [](const Bindings& bindings, std::vector<std::type_index>& visited) -> Result<void> {
      return bindings.verify_type<Element>(visited);
    };
    custom_decoders_.emplace(typeid(T), decode);
    verifiers_.emplace(typeid(T), verify);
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
    // Duplicate tags are rejected at registration time, not on the first
    // request. The views are only used during this call and never stored.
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
    // As with struct fields, case tags are copied into owned storage. The
    // decoder then matches the discriminator string against this tuple.
    auto owned_cases = std::make_tuple(own_variant_case(cases)...);
    const auto decode = [prop = std::string(discriminator_property), owned_cases = std::move(owned_cases)](
                            const Bindings& bindings, detail::DecodeContext& context, ValueView input,
                            void* destination) {
      constexpr bool has_default = (detail::is_variant_default<Cases> || ...);
      if (!input.is_object()) {
        return context.report(oascpp::schema::SchemaError::type_mismatch, "expected an object", input, "object");
      }
      // Decode one alternative with the schema scope narrowed to the oneOf/anyOf
      // branch validation selected, so defaults come from the chosen branch.
      const auto decode_alt = [&](auto& alt) -> bool {
        const schema::SchemaId saved_schema = context.current_schema;
        const auto saved_overlay = context.schema_overlay;
        const schema::SchemaId branch_schema = detail::narrow_variant_schema(context, input);
        if (branch_schema != schema::no_schema) {
          context.current_schema = branch_schema;
          detail::clear_schema_overlay(context);
        }
        const bool decoded = bindings.decode_value(context, input, alt);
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
                if constexpr (detail::is_variant_default<CaseType>) {
                  using Alt = typename CaseType::type;
                  Alt alt{};
                  ok = decode_alt(alt);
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
      std::string_view tag;
      if (!disc.valid()) {
        // A discriminator omitted from the instance may still be resolved from
        // its schema-level `default` annotation.
        const ValueView default_disc = detail::discriminator_default_value(context, prop);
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
              if constexpr (!detail::is_variant_default<CaseType>) {
                if (tag != item.tag) {
                  return false;
                }
                using Alt = typename CaseType::type;
                Alt alt{};
                ok = decode_alt(alt);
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
   *
   * This check is deliberately separate from registration. A set of `bind()`
   * calls can be assembled in any order; calling `verify<T>()` once after setup
   * proves that the graph is complete before requests arrive. Primitive types
   * and bind_custom() decoders are treated as leaves. Containers recurse into
   * their value type; fixed-size array and matrix registrations verify their
   * element type; structs use the verifier captured by `bind()`; variants check
   * every alternative or their registered case verifier. Inline codecs
   * registered through bind_inline_codec() and compile-time BindingValueCodec
   * specialisations are opaque: nested types used inside their decode() are not
   * discovered and must be verified separately.
   */
  template <class T>
  [[nodiscard]] Result<void> verify() const {
    std::vector<std::type_index> visited;
    return verify_type<T>(visited);
  }

  /**
   * @brief Decodes @p input into T using the registered decoders only.
   *
   * No compiled schema is attached to the DecodeContext. Nested fields can
   * still be decoded because binding descriptors define the member mapping,
   * but schema `default` fallback is unavailable in this overload.
   */
  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView input) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(std::is_default_constructible_v<T>, "bound type must be default-constructible");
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
   *
   * This is the overload used by OpenAPI `Target::decode<T>(..., bindings)`.
   * The schema does not replace the binding descriptors: it only supplies child
   * `SchemaId`s and `default` annotations while walking nested values.
   */
  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView input, const schema::CompiledSchema& schema, schema::SchemaId entry,
                                       DecodeOptions options = {}) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    static_assert(std::is_default_constructible_v<T>, "bound type must be default-constructible");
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
  // Compile-time carrier used by member_tag() to recover the member type from
  // a FieldDescriptor without constructing an owner object.
  template <class T>
  struct TypeTag {
    using type = T;
  };

  // Runtime-owned form of FieldDescriptor. The string is copied because the
  // public descriptor may contain a non-owning string_view.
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

  // `visited` prevents infinite recursion for recursive struct graphs. A type
  // that is already on the verification path is considered reachable, so the
  // verifier does not walk the same cycle forever.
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

  // Recursive registration proof for one target type. The `if constexpr` chain
  // mirrors decode_value(), so verification and decoding agree on which types
  // are leaves and which require nested registrations.
  template <class T>
  Result<void> verify_type(std::vector<std::type_index>& visited) const {
    static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                  "bound type must be an unqualified non-reference type");
    if constexpr (detail::is_bound_optional<T>) {
      return verify_type<typename T::value_type>(visited);
    } else {
      if (custom_decoders_.find(typeid(T)) != custom_decoders_.end()) {
        const auto verifier = verifiers_.find(typeid(T));
        if (verifier == verifiers_.end()) {
          return Result<void>{};
        }
        const std::type_index key(typeid(T));
        if (contains_type(visited, key)) {
          return Result<void>{};
        }
        visited.push_back(key);
        return verifier->second(*this, visited);
      }
      if constexpr (detail::has_binding_value_codec<T>) {
        static_assert(
            detail::is_inline_binding_value<T>,
            "BindingValueCodec requires a small, default-constructible inline value with trivial destruction");
        return Result<void>{};
      } else if constexpr (std::is_same_v<T, bool> || std::is_arithmetic_v<T> || std::is_same_v<T, std::string> ||
                           detail::is_bound_filesystem_path<T> || detail::is_bound_chrono_duration<T> ||
                           detail::is_bound_system_time_point<T>) {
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
                     const OwnedField<Owner, Member>& field) const;

  template <class T>
  bool decode_value(detail::DecodeContext& context, ValueView input, T& output) const;

  // One step of the unregistered-variant trial. Each alternative gets a fresh
  // DecodeContext so failed attempts cannot leak diagnostics into the caller.
  // The path/schema/options are copied, but the accumulated errors are not.
  // The recursion stops after two matches because the result is already known
  // to be ambiguous.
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
      trial.schema_overlay = context.schema_overlay;
      trial.options = context.options;
      trial.depth = context.depth;
      trial.active_defaults = context.active_defaults;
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

  template <std::size_t I, class Variant>
  bool decode_variant_index_step(detail::DecodeContext& trial, ValueView input, std::size_t target,
                                 std::optional<Variant>& matched_value) const {
    if constexpr (I < std::variant_size_v<Variant>) {
      if (I == target) {
        std::variant_alternative_t<I, Variant> candidate{};
        if (!decode_value(trial, input, candidate)) {
          return false;
        }
        matched_value.emplace(std::in_place_index<I>, std::move(candidate));
        return true;
      }
      return decode_variant_index_step<I + 1>(trial, input, target, matched_value);
    } else {
      return false;
    }
  }

  template <class Variant>
  bool decode_variant_one_of(detail::DecodeContext& context, ValueView input, Variant& output) const {
    const schema::SchemaId saved_schema = context.current_schema;
    const auto saved_overlay = context.schema_overlay;
    const schema::CompositionBranchMatch branch_match =
        (context.schema != nullptr && context.current_schema != schema::no_schema)
            ? schema::matching_composition_branch(*context.schema, context.current_schema, input)
            : schema::CompositionBranchMatch{};
    if (branch_match.schema != schema::no_schema) {
      // Restrict every trial to the branch validation selected; defaults and
      // child schemas from other branches must not leak into the alternative.
      context.current_schema = branch_match.schema;
      detail::clear_schema_overlay(context);
    }
    std::size_t matches = 0;
    std::optional<Variant> matched_value;
    decode_variant_one_of_step<0>(context, input, matches, matched_value);
    if (matches == 1) {
      context.current_schema = saved_schema;
      context.schema_overlay = saved_overlay;
      output = std::move(*matched_value);
      return true;
    }
    // When multiple C++ alternatives decode the same object (for example a
    // struct whose extra fields are optional), break the tie with the schema
    // branch index if the variant's arity matches the oneOf/anyOf run.
    if (matches > 1 && branch_match.schema != schema::no_schema &&
        branch_match.branch_count == std::variant_size_v<Variant>) {
      detail::DecodeContext trial;
      trial.tokens = context.tokens;
      trial.schema = context.schema;
      trial.current_schema = context.current_schema;
      trial.options = context.options;
      trial.depth = context.depth;
      trial.active_defaults = context.active_defaults;
      std::optional<Variant> tie_value;
      if (decode_variant_index_step<0>(trial, input, branch_match.index, tie_value)) {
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

  // Type-erased function signatures stored in the registry. The `void*`
  // destination is always obtained from an lvalue of the registered C++ type,
  // so the cast inside each registration is safe by construction.
  using Decoder = std::function<bool(const Bindings&, detail::DecodeContext&, ValueView, void*)>;
  using Verifier = std::function<Result<void>(const Bindings&, std::vector<std::type_index>&)>;

  // Built-in/object/enum/variant decoders.
  std::unordered_map<std::type_index, Decoder> decoders_;
  // User callbacks and inline codecs; checked before decoders_ and built-ins.
  std::unordered_map<std::type_index, Decoder> custom_decoders_;
  // Recursive completeness checks captured at registration time.
  std::unordered_map<std::type_index, Verifier> verifiers_;
};

namespace detail {

struct RuntimeDecodePolicy {
  const Bindings& bindings;

  template <class T>
  DecodeOverrideResult decode_override(DecodeContext& context, ValueView input, T& output) const {
    const auto custom = bindings.custom_decoders_.find(typeid(T));
    if (custom == bindings.custom_decoders_.end()) {
      return DecodeOverrideResult::none;
    }
    return custom->second(bindings, context, input, std::addressof(output)) ? DecodeOverrideResult::matched
                                                                            : DecodeOverrideResult::failed;
  }

  template <class T>
  bool decode_complex(DecodeContext& context, ValueView input, T& output) const {
    if constexpr (std::is_enum_v<T>) {
      const auto decoder = bindings.decoders_.find(typeid(T));
      if (decoder == bindings.decoders_.end()) {
        return context.report(BindingError::not_registered, "C++ enum type has no registered binding", input);
      }
      return decoder->second(bindings, context, input, std::addressof(output));
    } else if constexpr (is_bound_variant<T>) {
      const auto decoder = bindings.decoders_.find(typeid(T));
      if (decoder != bindings.decoders_.end()) {
        return decoder->second(bindings, context, input, std::addressof(output));
      }
      return bindings.decode_variant_one_of(context, input, output);
    } else {
      static_assert(std::is_class_v<T>, "Unsupported oascpp binding type");
      const auto decoder = bindings.decoders_.find(typeid(T));
      if (decoder == bindings.decoders_.end()) {
        return context.report(BindingError::not_registered, "C++ type has no registered object binding", input);
      }
      if (!input.is_object()) {
        return context.report(schema::SchemaError::type_mismatch, "expected an object", input, "object");
      }
      return decoder->second(bindings, context, input, std::addressof(output));
    }
  }
};

template <class T, class Codec>
bool decode_runtime_inline_codec(Codec& codec, const Bindings& bindings, DecodeContext& context, ValueView input,
                                 T& output) {
  const RuntimeDecodePolicy policy{bindings};
  DecodeAccess<RuntimeDecodePolicy> decoder(policy, context);
  return static_cast<bool>(codec.decode(decoder, input, output));
}

template <class T, class Element, std::size_t N, class Assign>
bool decode_runtime_fixed_array(Assign& assign, const Bindings& bindings, DecodeContext& context, ValueView input,
                                T& output) {
  const RuntimeDecodePolicy policy{bindings};
  DecodeAccess<RuntimeDecodePolicy> decoder(policy, context);
  return decode_fixed_array_impl<Element, N>(decoder, input, output, assign);
}

template <class T, class Element, std::size_t Rows, std::size_t Cols, class Assign>
bool decode_runtime_fixed_matrix(Assign& assign, FixedMatrixEncoding encoding, const Bindings& bindings,
                                 DecodeContext& context, ValueView input, T& output) {
  const RuntimeDecodePolicy policy{bindings};
  DecodeAccess<RuntimeDecodePolicy> decoder(policy, context);
  return decode_fixed_matrix_impl<Element, Rows, Cols>(decoder, encoding, input, output, assign);
}

}  // namespace detail

template <class T>
bool Bindings::decode_value(detail::DecodeContext& context, ValueView input, T& output) const {
  return detail::decode_core<T>(detail::RuntimeDecodePolicy{*this}, context, input, output);
}

template <class T, class Owner, class Member>
bool Bindings::decode_member(detail::DecodeContext& context, ValueView input, T& output,
                             const OwnedField<Owner, Member>& field) const {
  return detail::decode_bound_field(detail::RuntimeDecodePolicy{*this}, context, input, output, field.name,
                                    field.member);
}

}  // namespace oascpp

// Thin syntax sugar. It also keeps example/application code from repeating the
// explicit template argument list on every bind call.
#define OASCPP_BIND(registry, type, ...) (registry).bind<type>(__VA_ARGS__)

// Optional third-party value codecs are opt-in: include
// <oascpp/binding/ext.hpp> or an individual ext/<library>.hpp header explicitly.
