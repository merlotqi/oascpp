/**
 * @file schema.cpp
 * @brief The owning Schema wrapper: document lifetime plus a compiled graph.
 *
 * CompiledSchema borrows source nodes by raw pointer, so something has to own the
 * ParsedDocument for exactly as long as the graph lives. Schema is that owner, and
 * it is the reason compile() takes the document by value: the wrapper can then
 * hand out root() and document() views that stay valid.
 *
 * The accessors below are intentionally total: an invalid Schema returns an empty
 * document or an invalid view instead of asserting, so a default-constructed
 * Schema is usable in diagnostics.
 */

#include <memory>
#include <oascpp/schema/schema.hpp>
#include <utility>

namespace oascpp::schema {

Result<Schema> Schema::compile(ParsedDocument document, const CompileOptions& options) {
  Result<CompiledSchema> compiled = compile_schema(std::move(document), options);
  if (!compiled) {
    return compiled.error();
  }
  Schema schema;
  schema.compiled_ = std::move(compiled.value());
  return schema;
}

bool Schema::valid() const noexcept { return compiled_.valid(); }

const CompiledSchema& Schema::compiled() const noexcept { return compiled_; }

const ParsedDocument& Schema::document() const noexcept { return compiled_.document(); }

ValueView Schema::root() const noexcept { return compiled_.document().root(); }

ValidationResult Schema::validate(ValueView instance, ValidationOptions options) const {
  return schema::validate(compiled_, instance, std::move(options));
}

EvaluationResult Schema::evaluate(ValueView instance, ValidationOptions options) const {
  return schema::evaluate(compiled_, instance, std::move(options));
}

}  // namespace oascpp::schema
