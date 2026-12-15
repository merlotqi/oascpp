/**
 * @file output.hpp
 * @brief Annotation log and oascpp's compact validation-output surface.
 *
 * Kept separate from error.hpp so ValidationResult stays usable by Bindings and
 * OpenAPI layers without pulling in DocumentRef, Annotation or OutputNode.
 *
 * The log itself is flat. `detailed` wraps those entries in one root OutputNode
 * with two flat child lists. It is a library-specific diagnostic representation,
 * not a conforming implementation of the 2020-12 Standard Output Format's
 * hierarchical detailed or verbose representations.
 */

#pragma once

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

/**
 * @brief How much output the validation pass builds.
 * @note flag collects only what unevaluated* needs; basic is a flat list of
 *       every annotation and error with standard locations; detailed wraps the
 *       same flat entries in a root OutputNode. The 2020-12 Standard Output
 *       Format's verbose representation is not currently supported.
 */
enum class OutputFormat : std::uint8_t {
  flag = 0,
  basic = 1,
  detailed = 2,
};

/**
 * @brief Compact variant covering applicator, assertion and metadata annotations.
 * @note bool: items/additionalProperties/readOnly; size_t: prefixItems count;
 *       vector<string_view>: evaluated property names; vector<size_t>: contains
 *       indices; DocumentRef: zero-copy metadata value such as title or default.
 */
struct AnnotationValue {
  AnnotationValue() = default;
  explicit AnnotationValue(bool value) : data(value) {}
  explicit AnnotationValue(std::size_t value) : data(value) {}
  explicit AnnotationValue(std::vector<std::string_view> value) : data(std::move(value)) {}
  explicit AnnotationValue(std::vector<std::size_t> value) : data(std::move(value)) {}
  explicit AnnotationValue(DocumentRef value) : data(value) {}

  std::variant<bool, std::size_t, std::vector<std::string_view>, std::vector<std::size_t>, DocumentRef> data;
};

/** @brief One keyword annotation from a validation pass. */
struct Annotation {
  /** @brief Keyword name, borrowed from the compiled schema text pool. */
  std::string_view keyword;
  // Arena index of the instance the annotation applies to; the fast lookup key
  // for unevaluatedProperties / unevaluatedItems.
  std::uint32_t instance_index = 0;
  // Materialised JSON Pointers, populated for basic and detailed output only.
  std::string instance_location;
  std::string keyword_location;
  // Reserved and currently always empty: the evaluator does not track a
  // document-absolute base, so only the resource-relative keyword location is
  // known. The field exists so that filling it later is not a layout break.
  std::string absolute_keyword_location;
  AnnotationValue value;
};

/** @brief One node of oascpp's shallow, library-specific detailed representation. */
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

/**
 * @brief Validation outcome plus the annotation log and optional output wrapper.
 * @note Forwarding helpers keep call sites that only care about validity unchanged.
 *       keyword and value views borrow from the compiled schema and source documents.
 */
class EvaluationResult {
 public:
  EvaluationResult() = default;

  [[nodiscard]] bool ok() const noexcept { return validation.ok(); }
  explicit operator bool() const noexcept { return ok(); }
  [[nodiscard]] bool complete() const noexcept { return validation.complete(); }

  [[nodiscard]] const std::vector<ValidationError>& errors() const noexcept { return validation.errors(); }
  [[nodiscard]] std::size_t error_count() const noexcept { return validation.error_count(); }
  [[nodiscard]] const ValidationError* first_error() const noexcept { return validation.first_error(); }
  [[nodiscard]] std::error_code first_error_code() const noexcept { return validation.first_error_code(); }

  ValidationResult validation;
  // Populated when output_format is basic or detailed.
  std::vector<Annotation> annotations;
  // Populated when output_format is detailed; a library-specific root with flat
  // child lists, not a hierarchical or verbose Standard Output tree.
  std::optional<OutputNode> output;
};

}  // namespace oascpp::schema
