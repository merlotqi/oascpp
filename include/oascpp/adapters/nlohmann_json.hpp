/**
 * @file nlohmann_json.hpp
 * @brief Opt-in nlohmann/json adapter; compiles to nothing when the library is absent.
 */

#pragma once

// Callers may predefine OASCPP_HAS_NLOHMANN_JSON to 0 or 1 to override detection.
#if !defined(OASCPP_HAS_NLOHMANN_JSON)
#if defined(__has_include)
#if __has_include(<nlohmann/json.hpp>)
#define OASCPP_HAS_NLOHMANN_JSON 1
#else
#define OASCPP_HAS_NLOHMANN_JSON 0
#endif
#else
#define OASCPP_HAS_NLOHMANN_JSON 0
#endif
#endif

#if OASCPP_HAS_NLOHMANN_JSON

#include <cstddef>
#include <cstdint>
#include <exception>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "oascpp/document_builder.hpp"
#include "oascpp/error.hpp"
#include "oascpp/openapi/document.hpp"
#include "oascpp/result.hpp"
#include "oascpp/schema/schema.hpp"
#include "oascpp/value.hpp"

namespace oascpp::adapters {
namespace nlohmann_json {

// Translates one backend value into arena nodes, recursively. Arrays and objects
// keep backend order; object member names are copied into the arena. `depth`
// bounds the translator's own recursion so deeply nested input reports a parse
// error instead of exhausting the host stack.
inline DocumentBuilder::NodeId build_node(DocumentBuilder& builder, const ::nlohmann::json& value, std::size_t depth,
                                          std::size_t max_depth) {
  if (depth > max_depth) {
    throw std::runtime_error("JSON nesting depth exceeded");
  }
  switch (value.type()) {
    case ::nlohmann::json::value_t::null:
      return builder.make_null();
    case ::nlohmann::json::value_t::boolean:
      return builder.make_boolean(value.get<bool>());
    case ::nlohmann::json::value_t::number_unsigned:
      return builder.make_unsigned(value.get<std::uint64_t>());
    case ::nlohmann::json::value_t::number_integer:
      return builder.make_integer(value.get<std::int64_t>());
    case ::nlohmann::json::value_t::number_float:
      return builder.make_real(value.get<double>());
    case ::nlohmann::json::value_t::string: {
      const ::nlohmann::json::string_t& text = value.get_ref<const ::nlohmann::json::string_t&>();
      return builder.make_string(std::string_view(text.data(), text.size()));
    }
    case ::nlohmann::json::value_t::array: {
      const DocumentBuilder::NodeId id = builder.make_array();
      for (const ::nlohmann::json& element : value) {
        builder.append(id, build_node(builder, element, depth + 1, max_depth));
      }
      return id;
    }
    case ::nlohmann::json::value_t::object: {
      const DocumentBuilder::NodeId id = builder.make_object();
      for (auto member = value.begin(); member != value.end(); ++member) {
        const ::nlohmann::json::string_t& key = member.key();
        builder.append_member(id, std::string_view(key.data(), key.size()),
                              build_node(builder, member.value(), depth + 1, max_depth));
      }
      return id;
    }
    default:
      break;
  }
  return builder.make_null();
}

/** @brief Compatibility overload using the default nesting-depth budget. */
inline DocumentBuilder::NodeId build_node(DocumentBuilder& builder, const ::nlohmann::json& value) {
  return build_node(builder, value, 0, 128);
}

/**
 * @brief Parses JSON text into an arena document.
 * @param input JSON text.
 * @param max_depth Maximum nesting depth accepted by the arena translator.
 * @note Backend exceptions propagate; use try_parse() for a Result instead.
 */
inline ParsedDocument parse(std::string_view input, std::size_t max_depth = 128) {
  const ::nlohmann::json parsed = ::nlohmann::json::parse(input.begin(), input.end());

  DocumentBuilder builder;
  builder.reserve(input.size() / 16 + 4, input.size());
  const DocumentBuilder::NodeId root = build_node(builder, parsed, 0, max_depth);
  static_cast<void>(root);
  return builder.finish();
}

/** @brief Non-throwing variant of parse(); reports backend failures as CoreError::parse_error. */
inline Result<ParsedDocument> try_parse(std::string_view input, std::size_t max_depth = 128) noexcept {
  try {
    return parse(input, max_depth);
  } catch (const std::exception& failure) {
    return Error{CoreError::parse_error, failure.what()};
  } catch (...) {
    return Error{CoreError::parse_error, "unknown parse failure"};
  }
}

/** @brief Parses JSON text and compiles it into an owning schema::Schema in one step. */
[[nodiscard]] inline Result<schema::Schema> load_schema(
    std::string_view input, const schema::CompileOptions& options = schema::CompileOptions(),
    std::size_t max_parse_depth = 128) {
  Result<ParsedDocument> parsed = try_parse(input, max_parse_depth);
  if (!parsed) {
    return parsed.error();
  }
  return schema::Schema::compile(std::move(parsed).value(), options);
}

/** @brief Parses JSON text and compiles it into an owning openapi::Document in one step. */
[[nodiscard]] inline Result<openapi::Document> load_openapi(
    std::string_view input, openapi::CompileOptions options = openapi::CompileOptions(),
    std::size_t max_parse_depth = 128) {
  Result<ParsedDocument> parsed = try_parse(input, max_parse_depth);
  if (!parsed) {
    return parsed.error();
  }
  return openapi::Document::compile(std::move(parsed).value(), std::move(options));
}

}  // namespace nlohmann_json
}  // namespace oascpp::adapters

#endif  // OASCPP_HAS_NLOHMANN_JSON
