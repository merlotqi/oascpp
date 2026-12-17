/**
 * @file decode_core.hpp
 * @brief Shared decoder core for runtime and compile-time bindings.
 *
 * The two public binding paths differ only in how complex types are resolved:
 * the runtime path consults type-erased registries, while the static path uses
 * `BindingTraits<T>`. Value conversion, optional handling, schema/default
 * propagation, diagnostics, containers, and value codecs are identical and
 * live here so the two paths cannot drift apart.
 */

#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <oascpp/binding/codec.hpp>
#include <oascpp/binding/detail/decode_helpers.hpp>
#include <oascpp/binding/detail/standard_types.hpp>
#include <oascpp/binding/detail/traits.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace oascpp::detail {

/** Result of a policy-level decoder override such as bind_custom(). */
enum class DecodeOverrideResult : std::uint8_t {
  none,
  matched,
  failed,
};

template <class T, class Policy>
bool decode_core(const Policy& policy, DecodeContext& context, ValueView input, T& output);

/**
 * @brief Recursive decoder surface passed to value codecs.
 *
 * The access object borrows the per-decode context and the active binding
 * policy. A codec can decode scalar children without knowing which public
 * binding path invoked it.
 */
template <class Policy>
class DecodeAccess {
 public:
  DecodeAccess(const Policy& policy, DecodeContext& context) noexcept : policy_(policy), context_(context) {}

  template <class U>
  bool decode(ValueView input, U& output) const {
    return decode_core<U>(policy_, context_, input, output);
  }

  [[nodiscard]] DecodeContext& context() const noexcept { return context_; }

 private:
  const Policy& policy_;
  DecodeContext& context_;
};

[[nodiscard]] inline schema::SchemaId child_item_schema(const DecodeContext& context, schema::SchemaId parent,
                                                        std::size_t index) {
  if (context.schema == nullptr || parent == schema::no_schema) {
    return schema::no_schema;
  }
  const auto lookup = [&](schema::SchemaId scope) -> schema::SchemaId {
    if (scope == schema::no_schema) {
      return schema::no_schema;
    }
    schema::SchemaId direct = schema::no_schema;
    if (schema::try_direct_item_schema(*context.schema, scope, index, direct)) {
      return direct;
    }
    const std::vector<schema::SchemaId> candidates = schema::item_schemas(*context.schema, scope, index);
    return candidates.empty() ? schema::no_schema : candidates.front();
  };
  const schema::SchemaId primary = lookup(parent);
  if (primary != schema::no_schema) {
    return primary;
  }
  for (const schema::SchemaId extra : context.schema_overlay) {
    const schema::SchemaId found = lookup(extra);
    if (found != schema::no_schema) {
      return found;
    }
  }
  return schema::no_schema;
}

[[nodiscard]] inline schema::SchemaId child_property_schema(const DecodeContext& context, schema::SchemaId parent,
                                                            std::string_view name) {
  if (context.schema == nullptr || parent == schema::no_schema) {
    return schema::no_schema;
  }
  const auto lookup = [&](schema::SchemaId scope) -> schema::SchemaId {
    if (scope == schema::no_schema) {
      return schema::no_schema;
    }
    schema::SchemaId direct = schema::no_schema;
    if (schema::try_direct_property_schema(*context.schema, scope, name, direct)) {
      return direct;
    }
    const std::vector<schema::SchemaId> candidates = schema::matching_property_schemas(*context.schema, scope, name);
    return candidates.empty() ? schema::no_schema : candidates.front();
  };
  const schema::SchemaId primary = lookup(parent);
  if (primary != schema::no_schema) {
    return primary;
  }
  for (const schema::SchemaId extra : context.schema_overlay) {
    const schema::SchemaId found = lookup(extra);
    if (found != schema::no_schema) {
      return found;
    }
  }
  return schema::no_schema;
}

inline void clear_schema_overlay(DecodeContext& context) noexcept {
  while (!context.schema_overlay.empty()) {
    context.schema_overlay.pop_back();
  }
}

template <class Policy, class Owner, class Member>
bool decode_bound_field(const Policy& policy, DecodeContext& context, ValueView input, Owner& output,
                        std::string_view name, Member Owner::* member) {
  context.push_key(name);
  const schema::SchemaId saved_schema = context.current_schema;
  // Only pay for saving the overlay when a schema scope is actually attached:
  // the schema-less decode fast path must stay free of container construction.
  std::optional<oascpp::detail::SmallVector<schema::SchemaId, 4>> saved_overlay;
  ValueView member_view = input.find(name);
  const bool want_default = !member_view.valid() && context.options.apply_defaults;
  schema::SchemaId injected_schema = schema::no_schema;
  std::uint32_t injected_index = 0;
  bool recursive_default = false;

  if (context.schema != nullptr && saved_schema != schema::no_schema && (want_default || needs_child_schema<Member>)) {
    saved_overlay.emplace(context.schema_overlay);
    // Gather every schema that can describe this member: the primary scope and
    // any allOf sibling schemas in the overlay. Looking across the whole scope
    // lets a nested object declared in several allOf branches merge its fields
    // and defaults instead of losing all but the first branch.
    oascpp::detail::SmallVector<schema::SchemaId, 8> candidates;
    const auto collect_from = [&](schema::SchemaId scope_id) {
      if (scope_id == schema::no_schema) {
        return;
      }
      schema::SchemaId direct = schema::no_schema;
      if (schema::try_direct_property_schema(*context.schema, scope_id, name, direct)) {
        add_unique_schema(candidates, direct);
      } else {
        for (const schema::SchemaId candidate : schema::matching_property_schemas(*context.schema, scope_id, name)) {
          add_unique_schema(candidates, candidate);
        }
      }
    };
    collect_from(saved_schema);
    for (const schema::SchemaId extra : context.schema_overlay) {
      collect_from(extra);
    }

    if (want_default) {
      // The first candidate that declares a default wins. A default already
      // being expanded further up the path would recurse forever, so report it
      // as a circular reference instead of injecting it again.
      for (const schema::SchemaId candidate : candidates) {
        const ValueView def = lookup_schema_default(*context.schema, candidate);
        if (!def.valid()) {
          continue;
        }
        bool active = false;
        for (const typename DecodeContext::ActiveDefault& entry : context.active_defaults) {
          if (entry.schema == candidate && entry.value_index == def.index()) {
            active = true;
            break;
          }
        }
        if (active) {
          recursive_default = true;
          break;
        }
        member_view = def;
        injected_schema = candidate;
        injected_index = def.index();
        break;
      }
    }

    if (recursive_default) {
      context.current_schema = saved_schema;
      if (saved_overlay.has_value()) {
        context.schema_overlay = std::move(*saved_overlay);
      }
      context.report(CoreError::circular_reference, "recursive schema default cannot be applied", input,
                     "non-recursive default");
      context.pop_back();
      return false;
    }

    if (injected_schema != schema::no_schema) {
      context.current_schema = injected_schema;
      clear_schema_overlay(context);
      for (const schema::SchemaId candidate : candidates) {
        if (candidate != injected_schema) {
          context.schema_overlay.push_back(candidate);
        }
      }
    } else if (!candidates.empty()) {
      context.current_schema = candidates[0];
      clear_schema_overlay(context);
      for (std::size_t index = 1; index < candidates.size(); ++index) {
        context.schema_overlay.push_back(candidates[index]);
      }
    } else {
      context.current_schema = schema::no_schema;
      clear_schema_overlay(context);
    }
  }

  const bool pushed_default = injected_schema != schema::no_schema;
  if (pushed_default) {
    context.active_defaults.push_back({injected_schema, injected_index});
  }
  const bool ok = decode_core<Member>(policy, context, member_view, output.*member);
  if (pushed_default) {
    context.active_defaults.pop_back();
  }
  context.current_schema = saved_schema;
  if (saved_overlay.has_value()) {
    context.schema_overlay = std::move(*saved_overlay);
  }
  context.pop_back();
  return ok;
}

template <class Element, std::size_t N, class Decoder, class Output, class Assign>
bool decode_fixed_array_impl(Decoder& decoder, ValueView input, Output& output, Assign&& assign) {
  static_assert(N > 0, "fixed-size binding arrays must contain at least one element");
  static_assert(is_inline_binding_value<Element>,
                "fixed-size binding elements must be small stack values with trivial destruction");
  static_assert(N <= max_inline_binding_size / sizeof(Element),
                "fixed-size binding scratch storage exceeds max_inline_binding_size");
  using AssignResult = std::invoke_result_t<Assign&, const std::array<Element, N>&, Output&>;
  static_assert(std::is_void_v<AssignResult>, "fixed array assignment callback must return void");

  DecodeContext& context = decoder.context();
  if (!input.is_array()) {
    return context.report(schema::SchemaError::type_mismatch, "expected an array for a fixed-size binding", input,
                          "array");
  }
  if (input.size() != N) {
    return context.report(CoreError::invalid_value, "array length does not match the fixed-size binding", input,
                          "array with exact fixed length");
  }

  std::array<Element, N> values{};
  const schema::SchemaId saved_schema = context.current_schema;
  bool ok = true;
  std::size_t index = 0;
  for (ValueView child : input) {
    if constexpr (needs_child_schema<Element>) {
      context.current_schema = child_item_schema(context, saved_schema, index);
    }
    context.push_index(index);
    if (!decoder.template decode<Element>(child, values[index])) {
      ok = false;
    }
    context.pop_back();
    context.current_schema = saved_schema;
    ++index;
  }
  if (!ok) {
    return false;
  }
  assign(values, output);
  return true;
}

template <class Element, std::size_t Rows, std::size_t Cols, class Decoder, class Output, class Assign>
bool decode_fixed_matrix_impl(Decoder& decoder, FixedMatrixEncoding encoding, ValueView input, Output& output,
                              Assign&& assign) {
  static_assert(Rows > 0 && Cols > 0, "fixed-size matrices must have positive dimensions");
  static_assert(is_inline_binding_value<Element>,
                "fixed-size matrix elements must be small stack values with trivial destruction");
  static_assert(Rows * Cols <= max_inline_binding_size / sizeof(Element),
                "fixed-size matrix scratch storage exceeds max_inline_binding_size");
  using Values = std::array<Element, Rows * Cols>;
  using AssignResult = std::invoke_result_t<Assign&, const Values&, Output&>;
  static_assert(std::is_void_v<AssignResult>, "fixed matrix assignment callback must return void");

  DecodeContext& context = decoder.context();
  if (!input.is_array()) {
    return context.report(schema::SchemaError::type_mismatch, "expected an array for a fixed-size matrix", input,
                          "array");
  }

  Values values{};
  bool ok = true;
  const schema::SchemaId saved_schema = context.current_schema;

  if (encoding == FixedMatrixEncoding::nested_rows) {
    if (input.size() != Rows) {
      return context.report(CoreError::invalid_value, "matrix row count does not match the fixed-size binding", input,
                            "array with exact row count");
    }
    std::size_t row_index = 0;
    for (ValueView row : input) {
      schema::SchemaId row_schema = saved_schema;
      if constexpr (needs_child_schema<Element>) {
        row_schema = child_item_schema(context, saved_schema, row_index);
        context.current_schema = row_schema;
      }
      context.push_index(row_index);
      if (!row.is_array()) {
        context.report(schema::SchemaError::type_mismatch, "expected an array for a fixed-size matrix row", row,
                       "array");
        ok = false;
        context.pop_back();
        context.current_schema = saved_schema;
        ++row_index;
        continue;
      }
      if (row.size() != Cols) {
        context.report(CoreError::invalid_value, "matrix row length does not match the fixed-size binding", row,
                       "array with exact column count");
        ok = false;
        context.pop_back();
        context.current_schema = saved_schema;
        ++row_index;
        continue;
      }
      std::size_t col_index = 0;
      for (ValueView cell : row) {
        if constexpr (needs_child_schema<Element>) {
          context.current_schema = child_item_schema(context, row_schema, col_index);
        }
        context.push_index(col_index);
        if (!decoder.template decode<Element>(cell, values[row_index * Cols + col_index])) {
          ok = false;
        }
        context.pop_back();
        context.current_schema = row_schema;
        ++col_index;
      }
      context.pop_back();
      context.current_schema = saved_schema;
      ++row_index;
    }
  } else if (encoding == FixedMatrixEncoding::flat_row_major || encoding == FixedMatrixEncoding::flat_column_major) {
    constexpr std::size_t count = Rows * Cols;
    if (input.size() != count) {
      return context.report(CoreError::invalid_value, "matrix element count does not match the fixed-size binding",
                            input, "array with exact element count");
    }
    std::size_t input_index = 0;
    for (ValueView child : input) {
      if constexpr (needs_child_schema<Element>) {
        context.current_schema = child_item_schema(context, saved_schema, input_index);
      }
      context.push_index(input_index);
      const std::size_t output_index = encoding == FixedMatrixEncoding::flat_row_major
                                           ? input_index
                                           : (input_index % Rows) * Cols + input_index / Rows;
      if (!decoder.template decode<Element>(child, values[output_index])) {
        ok = false;
      }
      context.pop_back();
      context.current_schema = saved_schema;
      ++input_index;
    }
  } else {
    return context.report(CoreError::invalid_value, "unsupported fixed-size binding matrix encoding", input);
  }

  if (!ok) {
    return false;
  }
  assign(values, output);
  return true;
}

template <class T, class Policy>
bool decode_core(const Policy& policy, DecodeContext& context, ValueView input, T& output) {
  static_assert(!std::is_const_v<T> && !std::is_volatile_v<T> && !std::is_reference_v<T>,
                "bound type must be an unqualified non-reference type");
  struct DepthScope {
    std::size_t& depth;
    explicit DepthScope(std::size_t& slot) noexcept : depth(slot) { ++depth; }
    ~DepthScope() { --depth; }
  };
  if (context.depth >= DecodeContext::max_decode_depth) {
    const std::string expected = "depth <= " + std::to_string(DecodeContext::max_decode_depth);
    return context.report(CoreError::max_depth_exceeded, "decode nesting is too deep", input, expected);
  }
  const DepthScope depth_scope(context.depth);
  if (!input.valid() && !is_bound_optional<T>) {
    return context.report(CoreError::missing_field, "value needed by the C++ binding is missing", input);
  }

  if constexpr (is_bound_optional<T>) {
    if (!input.valid() || input.is_null()) {
      output.reset();
      return true;
    }
    // Decode into a temporary so a failed inner decode does not leave the
    // optional engaged with a partially written value.
    typename T::value_type value{};
    if (!decode_core<typename T::value_type>(policy, context, input, value)) {
      return false;
    }
    output = std::move(value);
    return true;
  } else {
    const DecodeOverrideResult override_result = policy.template decode_override<T>(context, input, output);
    if (override_result != DecodeOverrideResult::none) {
      return override_result == DecodeOverrideResult::matched;
    }

    if constexpr (has_binding_value_codec<T>) {
      static_assert(is_inline_binding_value<T>,
                    "BindingValueCodec requires a small, default-constructible inline value with trivial destruction");
      DecodeAccess<Policy> decoder(policy, context);
      return BindingValueCodec<T>::decode(decoder, input, output);
    } else if constexpr (is_bound_filesystem_path<T>) {
      return decode_bound_filesystem_path(context, input, output);
    } else if constexpr (is_bound_chrono_duration<T>) {
      return decode_bound_duration(context, input, output);
    } else if constexpr (is_bound_system_time_point<T>) {
      return decode_bound_system_time_point(context, input, output);
    } else if constexpr (std::is_same_v<T, bool>) {
      if (!input.is_boolean()) {
        return context.report(schema::SchemaError::type_mismatch, "expected a boolean", input, "boolean");
      }
      output = input.as_boolean();
      return true;
    } else if constexpr (std::is_integral_v<T>) {
      if (!input.is_number()) {
        return context.report(schema::SchemaError::type_mismatch, "expected an integer", input, "integer");
      }
      if (!assign_integer(input.as_number(), output)) {
        return context.report(CoreError::invalid_value, "value cannot be represented as the C++ integer type", input,
                              "integer in range");
      }
      return true;
    } else if constexpr (std::is_floating_point_v<T>) {
      if (!input.is_number()) {
        return context.report(schema::SchemaError::type_mismatch, "expected a number", input, "number");
      }
      if (input.is_integer()) {
        // Convert integer nodes directly into T so long double keeps all 64
        // bits instead of rounding through double first.
        const NumberView number = input.as_number();
        output = number.is_unsigned ? static_cast<T>(number.as_unsigned) : static_cast<T>(number.as_signed);
        return true;
      }
      const double value = input.as_double();
      if (!std::isfinite(value) || value < std::numeric_limits<T>::lowest() || value > std::numeric_limits<T>::max()) {
        return context.report(CoreError::invalid_value, "value is outside the C++ floating-point range", input,
                              "finite number in range");
      }
      output = static_cast<T>(value);
      return true;
    } else if constexpr (std::is_same_v<T, std::nullptr_t>) {
      if (!input.is_null()) {
        return context.report(schema::SchemaError::type_mismatch, "expected null", input, "null");
      }
      output = nullptr;
      return true;
    } else if constexpr (std::is_same_v<T, std::monostate>) {
      if (!input.is_null()) {
        return context.report(schema::SchemaError::type_mismatch, "expected null", input, "null");
      }
      return true;
    } else if constexpr (std::is_same_v<T, std::string>) {
      if (!input.is_string()) {
        return context.report(schema::SchemaError::type_mismatch, "expected a string", input, "string");
      }
      output = input.as_string();
      return true;
    } else if constexpr (is_bound_vector<T>) {
      if (!input.is_array()) {
        return context.report(schema::SchemaError::type_mismatch, "expected an array", input, "array");
      }
      output.clear();
      output.reserve(input.size());
      bool ok = true;
      const schema::SchemaId saved_schema = context.current_schema;
      std::size_t index = 0;
      for (ValueView child : input) {
        if constexpr (needs_child_schema<typename T::value_type>) {
          context.current_schema = child_item_schema(context, saved_schema, index);
        }
        context.push_index(index++);
        typename T::value_type element{};
        if (decode_core<typename T::value_type>(policy, context, child, element)) {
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
        return context.report(schema::SchemaError::type_mismatch, "expected an object", input, "object");
      }
      output.clear();
      bool ok = true;
      const schema::SchemaId saved_schema = context.current_schema;
      for (ValueView member : input) {
        if constexpr (needs_child_schema<typename T::mapped_type>) {
          context.current_schema = child_property_schema(context, saved_schema, member.key());
        }
        context.push_key(member.key());
        typename T::mapped_type value{};
        if (decode_core<typename T::mapped_type>(policy, context, member, value)) {
          output.insert_or_assign(std::string(member.key()), std::move(value));
        } else {
          ok = false;
        }
        context.pop_back();
        context.current_schema = saved_schema;
      }
      return ok;
    } else {
      return policy.template decode_complex<T>(context, input, output);
    }
  }
}

}  // namespace oascpp::detail

namespace oascpp {

template <class Element, std::size_t N, class Decoder, class Output, class Assign>
bool decode_fixed_array(Decoder& decoder, ValueView input, Output& output, Assign&& assign) {
  return detail::decode_fixed_array_impl<Element, N>(decoder, input, output, std::forward<Assign>(assign));
}

template <class Element, std::size_t Rows, std::size_t Cols, class Decoder, class Output, class Assign>
bool decode_fixed_matrix(Decoder& decoder, FixedMatrixEncoding encoding, ValueView input, Output& output,
                         Assign&& assign) {
  return detail::decode_fixed_matrix_impl<Element, Rows, Cols>(decoder, encoding, input, output,
                                                               std::forward<Assign>(assign));
}

}  // namespace oascpp
