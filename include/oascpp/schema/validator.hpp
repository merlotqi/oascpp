/**
 * @file validator.hpp
 * @brief Validation entry points and per-run options.
 */

#pragma once

#include <cstddef>
#include <functional>
#include <oascpp/error.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/output.hpp>
#include <oascpp/value.hpp>
#include <string_view>

namespace oascpp::schema {

/** @brief Called as (pattern, value); false means the string failed the pattern. */
using PatternMatcher = std::function<bool(std::string_view, std::string_view)>;
/** @brief Called as (format, value); false means the string failed the format. */
using FormatChecker = std::function<bool(std::string_view, std::string_view)>;

// Which side of an operation an instance represents. OpenAPI's readOnly means
// "responses only" and writeOnly "requests only"; `none` treats both as plain
// annotations.
/** @brief Which side of an exchange the instance represents, for readOnly/writeOnly enforcement. */
enum class AccessMode : std::uint8_t {
  none = 0,
  request = 1,
  response = 2,
};

/**
 * @brief Per-run options controlling output, optional callbacks and access direction.
 * @note Without pattern_matcher, an applicable pattern leaves the result incomplete;
 *       the same holds for an asserted format without format_checker. max_errors
 *       caps stored diagnostics but never turns a failure into a pass.
 */
struct ValidationOptions {
  /** @brief Maximum schema/instance nesting depth; exceeding it reports schema_invalid. */
  std::size_t max_depth = 512;
  /** @brief Maximum number of stored diagnostics; validity is still tracked. */
  std::size_t max_errors = 100;
  PatternMatcher pattern_matcher;
  FormatChecker format_checker;
  // Which output to build. `flag` keeps the hot path free of annotation
  // bookkeeping unless the schema uses unevaluated* keywords.
  OutputFormat output_format = OutputFormat::flag;
  // 2020-12 makes `format` an annotation by default. Set this to assert it, or
  // let the dialect's format-assertion vocabulary turn it on.
  bool format_assertion = false;
  // Enforce readOnly / writeOnly against this direction.
  AccessMode access_mode = AccessMode::none;
};

/**
 * @brief Validates instances against one compiled graph.
 * @note The compiled graph is immutable, so one Validator can be shared across concurrent runs.
 */
class Validator {
 public:
  explicit Validator(const CompiledSchema& schema, ValidationOptions options = ValidationOptions());

  [[nodiscard]] ValidationResult validate(ValueView instance) const;

  // Validates against a named entry of the graph instead of its root. A handle
  // outside the graph reports ErrorCode::schema_invalid.
  [[nodiscard]] ValidationResult validate(SchemaId entry, ValueView instance) const;

  // Same pass as validate(), plus the annotation log and optional output tree.
  [[nodiscard]] EvaluationResult evaluate(ValueView instance) const;
  [[nodiscard]] EvaluationResult evaluate(SchemaId entry, ValueView instance) const;

 private:
  const CompiledSchema& schema_;
  ValidationOptions options_;
};

// Free-function equivalents of the Validator methods.
[[nodiscard]] ValidationResult validate(const CompiledSchema& schema, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

[[nodiscard]] ValidationResult validate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

[[nodiscard]] EvaluationResult evaluate(const CompiledSchema& schema, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

[[nodiscard]] EvaluationResult evaluate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

}  // namespace oascpp::schema
