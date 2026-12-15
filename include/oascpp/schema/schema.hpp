/**
 * @file schema.hpp
 * @brief Umbrella header for the JSON Schema engine, plus an owning wrapper.
 *
 * The engine is usable without the wrapper: compile against a document you own,
 * then validate instances against the resulting graph.
 */

#pragma once

#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/compiler.hpp>
#include <oascpp/schema/dialect.hpp>
#include <oascpp/schema/inspect.hpp>
#include <oascpp/schema/registry.hpp>
#include <oascpp/schema/validator.hpp>

namespace oascpp::schema {

/** @brief Owns source documents together with their compiled graph. */
class Schema {
 public:
  Schema() = default;

  /**
   * @brief Compiles @p document and retains it alongside the graph.
   * @note The document is taken by value because the graph borrows its nodes.
   */
  [[nodiscard]] static Result<Schema> compile(ParsedDocument document,
                                              const CompileOptions& options = CompileOptions());

  [[nodiscard]] bool valid() const noexcept;
  [[nodiscard]] const CompiledSchema& compiled() const noexcept;
  // Invalid default-constructed schemas expose an empty document and invalid root.
  [[nodiscard]] const ParsedDocument& document() const noexcept;
  [[nodiscard]] ValueView root() const noexcept;
  [[nodiscard]] ValidationResult validate(ValueView instance,
                                          const ValidationOptions& options = ValidationOptions()) const;
  [[nodiscard]] EvaluationResult evaluate(ValueView instance,
                                          const ValidationOptions& options = ValidationOptions()) const;

 private:
  CompiledSchema compiled_;
};

}  // namespace oascpp::schema
