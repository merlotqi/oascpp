/**
 * @file yaml_cpp.hpp
 * @brief Opt-in yaml-cpp adapter; compiles to nothing when the library is absent.
 *
 * Scalars are typed with the YAML 1.2 Core Schema; quoted scalars stay strings.
 */

#pragma once
// Callers may predefine OASCPP_HAS_YAML_CPP to 0 or 1 to override detection.
#if !defined(OASCPP_HAS_YAML_CPP)
#if defined(__has_include)
#if __has_include(<yaml-cpp/yaml.h>)
#define OASCPP_HAS_YAML_CPP 1
#else
#define OASCPP_HAS_YAML_CPP 0
#endif
#else
#define OASCPP_HAS_YAML_CPP 0
#endif
#endif

#if OASCPP_HAS_YAML_CPP

#include <yaml-cpp/yaml.h>

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <oascpp/document_builder.hpp>
#include <oascpp/error.hpp>
#include <oascpp/result.hpp>
#include <oascpp/value.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "oascpp/openapi/document.hpp"
#include "oascpp/schema/schema.hpp"

namespace oascpp::adapters {
namespace yaml_cpp {

namespace detail {

inline bool is_ascii_whitespace(char ch) noexcept {
  return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
}

inline bool is_strict_decimal_integer(const std::string& raw) noexcept {
  if (raw.empty()) {
    return false;
  }
  std::size_t pos = 0;
  if (raw[pos] == '+' || raw[pos] == '-') {
    ++pos;
  }
  if (pos == raw.size()) {
    return false;
  }
  for (; pos < raw.size(); ++pos) {
    if (raw[pos] < '0' || raw[pos] > '9') {
      return false;
    }
  }
  return true;
}

}  // namespace detail

// Resolves one YAML scalar node under YAML 1.2 Core Schema typing rules.
// Quoted scalars (tag "!") always stay strings.
inline DocumentBuilder::NodeId parse_scalar(DocumentBuilder& builder, const ::YAML::Node& node) {
  const std::string& raw = node.Scalar();
  if (node.Tag() == "!") {
    return builder.make_string(std::string_view(raw.data(), raw.size()));
  }

  if (raw.empty() || raw == "null" || raw == "Null" || raw == "NULL" || raw == "~") {
    return builder.make_null();
  }
  if (raw == "true" || raw == "True" || raw == "TRUE") {
    return builder.make_boolean(true);
  }
  if (raw == "false" || raw == "False" || raw == "FALSE") {
    return builder.make_boolean(false);
  }

  if (detail::is_strict_decimal_integer(raw)) {
    errno = 0;
    char* end = nullptr;
    const long long signed_val = std::strtoll(raw.c_str(), &end, 10);
    if (errno == 0 && end == raw.c_str() + raw.size()) {
      return builder.make_integer(static_cast<std::int64_t>(signed_val));
    }
    if (errno == ERANGE && raw[0] != '-') {
      errno = 0;
      end = nullptr;
      const unsigned long long unsigned_val = std::strtoull(raw.c_str(), &end, 10);
      if (errno == 0 && end == raw.c_str() + raw.size()) {
        return builder.make_unsigned(static_cast<std::uint64_t>(unsigned_val));
      }
    }
  }

  if (!detail::is_ascii_whitespace(raw[0]) && raw.find('x') == std::string::npos &&
      raw.find('X') == std::string::npos) {
    errno = 0;
    char* end = nullptr;
    const double real_val = std::strtod(raw.c_str(), &end);
    if (errno == 0 && end == raw.c_str() + raw.size() && std::isfinite(real_val)) {
      return builder.make_real(real_val);
    }
  }

  return builder.make_string(std::string_view(raw.data(), raw.size()));
}

// Translates one yaml-cpp node into arena nodes, recursively. Sequences and
// mappings preserve backend order; mapping keys must be scalars.
inline DocumentBuilder::NodeId build_node(DocumentBuilder& builder, const ::YAML::Node& node, std::size_t depth,
                                          std::size_t max_depth) {
  if (depth > max_depth) {
    throw std::runtime_error("YAML nesting depth exceeded");
  }

  switch (node.Type()) {
    case ::YAML::NodeType::Null:
    case ::YAML::NodeType::Undefined:
      return builder.make_null();
    case ::YAML::NodeType::Scalar:
      return parse_scalar(builder, node);
    case ::YAML::NodeType::Sequence: {
      const DocumentBuilder::NodeId id = builder.make_array();
      for (const ::YAML::Node& child : node) {
        builder.append(id, build_node(builder, child, depth + 1, max_depth));
      }
      return id;
    }
    case ::YAML::NodeType::Map: {
      const DocumentBuilder::NodeId id = builder.make_object();
      for (auto it = node.begin(); it != node.end(); ++it) {
        if (!it->first.IsScalar()) {
          throw std::runtime_error("YAML mapping key must be a scalar");
        }
        const std::string key = it->first.Scalar();
        builder.append_member(id, std::string_view(key.data(), key.size()),
                              build_node(builder, it->second, depth + 1, max_depth));
      }
      return id;
    }
  }
  return builder.make_null();
}

/**
 * @brief Parses YAML text into an arena document.
 * @param input YAML text.
 * @param max_depth Maximum nesting depth accepted by the translator.
 * @note Backend exceptions propagate; use try_parse() for a Result instead.
 */
inline ParsedDocument parse(std::string_view input, std::size_t max_depth = 128) {
  const ::YAML::Node parsed = ::YAML::Load(std::string(input));

  DocumentBuilder builder;
  builder.reserve(input.size() / 16 + 4, input.size());
  const DocumentBuilder::NodeId root = build_node(builder, parsed, 0, max_depth);
  static_cast<void>(root);
  return builder.finish();
}

/** @brief Non-throwing variant of parse(); reports failures as CoreError::parse_error. */
inline Result<ParsedDocument> try_parse(std::string_view input, std::size_t max_depth = 128) noexcept {
  try {
    return parse(input, max_depth);
  } catch (const std::exception& failure) {
    return Error{CoreError::parse_error, failure.what()};
  } catch (...) {
    return Error{CoreError::parse_error, "unknown parse failure"};
  }
}

/** @brief Parses YAML text and compiles it into an owning schema::Schema in one step. */
[[nodiscard]] inline Result<schema::Schema> load_schema(
    std::string_view input, const schema::CompileOptions& options = schema::CompileOptions(),
    std::size_t max_parse_depth = 128) {
  Result<ParsedDocument> parsed = try_parse(input, max_parse_depth);
  if (!parsed) {
    return parsed.error();
  }
  return schema::Schema::compile(std::move(parsed).value(), options);
}

/** @brief Parses YAML text and compiles it into an owning openapi::Document in one step. */
[[nodiscard]] inline Result<openapi::Document> load_openapi(std::string_view input,
                                                            openapi::CompileOptions options = openapi::CompileOptions(),
                                                            std::size_t max_parse_depth = 128) {
  Result<ParsedDocument> parsed = try_parse(input, max_parse_depth);
  if (!parsed) {
    return parsed.error();
  }
  return openapi::Document::compile(std::move(parsed).value(), std::move(options));
}

}  // namespace yaml_cpp
}  // namespace oascpp::adapters

#endif  // OASCPP_HAS_YAML_CPP
