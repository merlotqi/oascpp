#pragma once

// Annotation and Standard Output Format surface for JSON Schema 2020-12.
//
// The annotation log is deliberately schema-specific, so it lives here rather
// than in oascpp/error.hpp: ValidationResult stays usable by Bindings and future
// OpenAPI layers without pulling in DocumentRef, Annotation or OutputNode.

#include <cstddef>
#include <cstdint>
#include <oascpp/error.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace oascpp::schema {

// flag     - collect only what unevaluatedProperties/Items needs; no locations.
// basic    - flat list of every annotation and error with standard locations.
// detailed - hierarchical tree matching the 2020-12 Standard Output Format.
enum class OutputFormat : std::uint8_t {
  flag = 0,
  basic = 1,
  detailed = 2,
};

// Compact variant covering applicator, assertion and metadata annotations.
struct AnnotationValue {
  AnnotationValue() = default;
  explicit AnnotationValue(bool value) : data(value) {}
  explicit AnnotationValue(std::size_t value) : data(value) {}
  explicit AnnotationValue(std::vector<std::string_view> value) : data(std::move(value)) {}
  explicit AnnotationValue(std::vector<std::size_t> value) : data(std::move(value)) {}
  explicit AnnotationValue(DocumentRef value) : data(value) {}

  // bool                                    - items/additionalProperties/readOnly/...
  // std::size_t                             - prefixItems covered count
  // std::vector<std::string_view>           - evaluated object property names
  // std::vector<std::size_t>                - evaluated array indices from contains
  // DocumentRef                             - zero-copy metadata value (title, default, ...)
  std::variant<bool, std::size_t, std::vector<std::string_view>, std::vector<std::size_t>, DocumentRef> data;
};

struct Annotation {
  std::string_view keyword;
  // Arena index of the instance the annotation applies to; the fast lookup key
  // for unevaluatedProperties / unevaluatedItems.
  std::uint32_t instance_index = 0;
  // Materialised JSON Pointers, populated for basic and detailed output only.
  std::string instance_location;
  std::string keyword_location;
  std::string absolute_keyword_location;
  AnnotationValue value;
};

// One node of the hierarchical 2020-12 Standard Output Format tree.
struct OutputNode {
  bool valid = true;
  std::string keyword_location;
  std::string absolute_keyword_location;
  std::string instance_location;
  std::string error;
  std::optional<AnnotationValue> annotation;
  std::vector<OutputNode> errors;
  std::vector<OutputNode> annotations;
};

// Validation outcome plus the annotation log and optional output tree. Forwarding
// helpers keep call sites that only care about validity unchanged.
class EvaluationResult {
 public:
  EvaluationResult() = default;

  [[nodiscard]] bool ok() const noexcept { return validation.ok(); }
  explicit operator bool() const noexcept { return ok(); }
  [[nodiscard]] bool complete() const noexcept { return validation.complete(); }

  [[nodiscard]] const std::vector<ValidationError>& errors() const noexcept { return validation.errors(); }
  [[nodiscard]] std::size_t error_count() const noexcept { return validation.error_count(); }
  [[nodiscard]] const ValidationError* first_error() const noexcept { return validation.first_error(); }
  [[nodiscard]] ErrorCode first_error_code() const noexcept { return validation.first_error_code(); }

  ValidationResult validation;
  // Populated when output_format is basic or detailed.
  std::vector<Annotation> annotations;
  // Populated when output_format is detailed.
  std::optional<OutputNode> output;
};

}  // namespace oascpp::schema
