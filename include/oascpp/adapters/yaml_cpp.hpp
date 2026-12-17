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

#include <algorithm>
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
#include <vector>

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
// Quoted scalars (tag "!") and explicitly tagged strings always stay strings.
inline DocumentBuilder::NodeId parse_scalar(DocumentBuilder& builder, const ::YAML::Node& node) {
  const std::string& raw = node.Scalar();
  const std::string& tag = node.Tag();
  if (tag == "!" || tag == "tag:yaml.org,2002:str" || tag == "!!str") {
    return builder.make_string(std::string_view(raw.data(), raw.size()));
  }
  if (tag == "tag:yaml.org,2002:null" || tag == "!!null") {
    return builder.make_null();
  }
  if (tag == "tag:yaml.org,2002:bool" || tag == "!!bool") {
    if (raw == "true" || raw == "True" || raw == "TRUE") {
      return builder.make_boolean(true);
    }
    if (raw == "false" || raw == "False" || raw == "FALSE") {
      return builder.make_boolean(false);
    }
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

struct YamlMember {
  std::string key;
  ::YAML::Node value;
};

inline bool is_yaml_merge_key(const ::YAML::Node& key) {
  return key.IsScalar() && key.Scalar() == "<<" && key.Tag() != "!";
}

inline bool has_member_named(const std::vector<YamlMember>& members, std::string_view name) {
  for (const YamlMember& member : members) {
    if (member.key == name) {
      return true;
    }
  }
  return false;
}

// Flattens YAML merge keys (`<<: *anchor` and sequences of anchors) into an
// ordered member list. Explicit members of the current mapping win over merged
// ones, and earlier merge sources win over later ones. `merge_steps` bounds
// expansion so a nested merge-key DAG cannot explode before build_node() runs.
inline void collect_yaml_members(const ::YAML::Node& map, std::vector<YamlMember>& out, std::size_t merge_depth,
                                 std::size_t& merge_steps, std::size_t max_merge_steps) {
  if (merge_depth > 32) {
    throw std::runtime_error("YAML merge nesting exceeded");
  }
  if (++merge_steps > max_merge_steps) {
    throw std::runtime_error("YAML node budget exceeded");
  }
  std::vector<std::string> explicit_names;
  for (auto it = map.begin(); it != map.end(); ++it) {
    if (!it->first.IsScalar()) {
      throw std::runtime_error("YAML mapping key must be a scalar");
    }
    if (!is_yaml_merge_key(it->first)) {
      explicit_names.push_back(it->first.Scalar());
    }
  }
  auto is_explicit = [&explicit_names](std::string_view name) {
    return std::find(explicit_names.begin(), explicit_names.end(), name) != explicit_names.end();
  };

  std::vector<YamlMember> merged;
  auto append_source = [&](const ::YAML::Node& source) {
    std::vector<YamlMember> source_members;
    collect_yaml_members(source, source_members, merge_depth + 1, merge_steps, max_merge_steps);
    for (YamlMember& member : source_members) {
      if (++merge_steps > max_merge_steps) {
        throw std::runtime_error("YAML node budget exceeded");
      }
      if (is_explicit(member.key) || has_member_named(merged, member.key)) {
        continue;
      }
      merged.push_back(std::move(member));
    }
  };

  for (auto it = map.begin(); it != map.end(); ++it) {
    if (!is_yaml_merge_key(it->first)) {
      continue;
    }
    const ::YAML::Node& source = it->second;
    if (source.IsMap()) {
      append_source(source);
    } else if (source.IsSequence()) {
      for (const ::YAML::Node& item : source) {
        if (!item.IsMap()) {
          throw std::runtime_error("YAML merge value must be a mapping or a sequence of mappings");
        }
        append_source(item);
      }
    } else {
      throw std::runtime_error("YAML merge value must be a mapping or a sequence of mappings");
    }
  }
  for (YamlMember& member : merged) {
    out.push_back(std::move(member));
  }
  for (auto it = map.begin(); it != map.end(); ++it) {
    if (!is_yaml_merge_key(it->first)) {
      out.push_back(YamlMember{it->first.Scalar(), it->second});
    }
  }
}

// Translates one yaml-cpp node into arena nodes, recursively. Sequences and
// mappings preserve backend order; mapping keys must be scalars. `node_count`
// is a total-node budget: yaml-cpp shares aliased subtrees, so without a budget
// a small alias DAG would expand exponentially in the arena.
inline DocumentBuilder::NodeId build_node(DocumentBuilder& builder, const ::YAML::Node& node, std::size_t depth,
                                          std::size_t max_depth, std::size_t& node_count, std::size_t max_nodes) {
  if (depth > max_depth) {
    throw std::runtime_error("YAML nesting depth exceeded");
  }
  if (++node_count > max_nodes) {
    throw std::runtime_error("YAML node budget exceeded");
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
        builder.append(id, build_node(builder, child, depth + 1, max_depth, node_count, max_nodes));
      }
      return id;
    }
    case ::YAML::NodeType::Map: {
      const DocumentBuilder::NodeId id = builder.make_object();
      std::vector<YamlMember> members;
      std::size_t merge_steps = 0;
      collect_yaml_members(node, members, 0, merge_steps, max_nodes);
      for (const YamlMember& member : members) {
        builder.append_member(id, std::string_view(member.key.data(), member.key.size()),
                              build_node(builder, member.value, depth + 1, max_depth, node_count, max_nodes));
      }
      return id;
    }
  }
  return builder.make_null();
}

/** @brief Compatibility overload using the default depth and node budgets. */
inline DocumentBuilder::NodeId build_node(DocumentBuilder& builder, const ::YAML::Node& node) {
  std::size_t node_count = 0;
  return build_node(builder, node, 0, 128, node_count, 1000000);
}

/**
 * @brief Parses YAML text into an arena document.
 * @param input YAML text.
 * @param max_depth Maximum nesting depth accepted by the translator.
 * @param max_nodes Maximum number of arena nodes accepted (bounds alias expansion).
 * @note Backend exceptions propagate; use try_parse() for a Result instead.
 */
inline ParsedDocument parse(std::string_view input, std::size_t max_depth = 128,
                            std::size_t max_nodes = 1000000) {
  const ::YAML::Node parsed = ::YAML::Load(std::string(input));

  DocumentBuilder builder;
  builder.reserve(input.size() / 16 + 4, input.size());
  std::size_t node_count = 0;
  const DocumentBuilder::NodeId root = build_node(builder, parsed, 0, max_depth, node_count, max_nodes);
  static_cast<void>(root);
  return builder.finish();
}

/** @brief Non-throwing variant of parse(); reports failures as CoreError::parse_error. */
inline Result<ParsedDocument> try_parse(std::string_view input, std::size_t max_depth = 128,
                                        std::size_t max_nodes = 1000000) noexcept {
  try {
    return parse(input, max_depth, max_nodes);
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
