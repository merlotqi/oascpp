#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <oascpp/binding/types.hpp>
#include <oascpp/error.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/value.hpp>
#include <string_view>
#include <type_traits>
#include <utility>

namespace oascpp::detail {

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

}  // namespace oascpp::detail
