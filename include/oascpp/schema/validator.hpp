#pragma once

#include <cstddef>
#include <functional>
#include <oascpp/error.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/output.hpp>
#include <oascpp/value.hpp>
#include <string_view>

namespace oascpp::schema {

using PatternMatcher = std::function<bool(std::string_view, std::string_view)>;
using FormatChecker = std::function<bool(std::string_view, std::string_view)>;

// Which side of an operation an instance represents. OpenAPI's readOnly means
// "responses only" and writeOnly "requests only"; `none` treats both as plain
// annotations.
enum class AccessMode : std::uint8_t {
  none = 0,
  request = 1,
  response = 2,
};

struct ValidationOptions {
  std::size_t max_depth = 512;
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

class Validator {
 public:
  explicit Validator(const CompiledSchema& schema, ValidationOptions options = ValidationOptions());

  [[nodiscard]] ValidationResult validate(ValueView instance) const;

  // Validates the instance against one entry of the compiled graph instead of
  // the graph root. A handle that is not part of the graph reports
  // ErrorCode::schema_invalid.
  [[nodiscard]] ValidationResult validate(SchemaId entry, ValueView instance) const;

  // Same validation pass, plus the annotation log and optional Standard Output
  // Format tree selected by options.output_format.
  [[nodiscard]] EvaluationResult evaluate(ValueView instance) const;
  [[nodiscard]] EvaluationResult evaluate(SchemaId entry, ValueView instance) const;

 private:
  const CompiledSchema& schema_;
  ValidationOptions options_;
};

[[nodiscard]] ValidationResult validate(const CompiledSchema& schema, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

[[nodiscard]] ValidationResult validate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

[[nodiscard]] EvaluationResult evaluate(const CompiledSchema& schema, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

[[nodiscard]] EvaluationResult evaluate(const CompiledSchema& schema, SchemaId entry, ValueView instance,
                                        const ValidationOptions& options = ValidationOptions());

}  // namespace oascpp::schema
