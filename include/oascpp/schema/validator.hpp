/**
 * @file validator.hpp
 * @brief Validation entry points and per-run options.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <oascpp/error.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/error.hpp>
#include <oascpp/schema/output.hpp>
#include <oascpp/value.hpp>
#include <string_view>

namespace oascpp::schema {

/** @brief Called as (pattern, value); false means the string failed the pattern. */
using PatternMatcher = std::function<bool(std::string_view, std::string_view)>;

/** @brief Result of evaluating one pattern against one string. */
enum class PatternMatchResult : std::uint8_t {
  /** @brief The pattern matched. */
  matched = 0,
  /** @brief The pattern was evaluated and did not match. */
  not_matched,
  /** @brief The pattern could not be evaluated completely. */
  unavailable,
};

/**
 * @brief Called as (pattern, value), preserving unavailable as a distinct result.
 *
 * Validation uses this callback in preference to PatternMatcher when both are set.
 * An unavailable result marks the validation incomplete instead of turning the
 * pattern into a false assertion.
 */
using PatternEvaluator = std::function<PatternMatchResult(std::string_view, std::string_view)>;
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
 * @note Without pattern_matcher or pattern_evaluator, patterns use the ECMA-262 engine
 *       compiled with the schema. A pattern that engine cannot evaluate leaves the result
 *       incomplete. The same holds for an asserted format without format_checker.
 *       max_errors caps stored diagnostics but never turns a failure into a pass.
 */
struct ValidationOptions {
  /** @brief Maximum schema/instance nesting depth; exceeding it reports max_depth_exceeded. */
  std::size_t max_depth = 256;
  /** @brief Maximum number of stored diagnostics; validity is still tracked. */
  std::size_t max_errors = 100;
  PatternMatcher pattern_matcher;
  /** @brief Preferred pattern callback that can distinguish unavailable evaluation. */
  PatternEvaluator pattern_evaluator;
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
  // outside the graph reports oascpp::schema::SchemaError::schema_invalid.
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
