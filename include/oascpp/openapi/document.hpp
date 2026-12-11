#pragma once

// Compiled OpenAPI 3.1 document: owns the root ParsedDocument and the compiled
// JSON Schema graph for all component and inline schemas, and exposes lookups
// and validation entry points by component name, operationId, or method+path.

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <oascpp/error.hpp>
#include <oascpp/openapi/model.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/compiler.hpp>
#include <oascpp/schema/registry.hpp>
#include <oascpp/schema/validator.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp::openapi {

namespace detail {
class OpenApiCompiler;
}  // namespace detail

struct CompileOptions {
  const schema::SchemaRegistry* registry = nullptr;
  schema::DocumentLoader document_loader;
  std::string base_uri;
  std::vector<schema::ExtensionVocabulary> extension_vocabularies;
  std::size_t max_schemas = std::size_t{1} << 20;
  std::size_t max_documents = 1024;
  std::size_t max_depth = 256;
};

class Document {
 public:
  Document() = default;

  [[nodiscard]] static Result<Document> compile(ParsedDocument document, CompileOptions options = {});

  [[nodiscard]] bool valid() const noexcept;
  [[nodiscard]] std::string_view openapi_version() const noexcept;
  [[nodiscard]] const Info& info() const noexcept;
  [[nodiscard]] const schema::CompiledSchema& schemas() const noexcept;
  [[nodiscard]] ValueView source_view(schema::DocumentRef ref) const noexcept;

  [[nodiscard]] schema::SchemaId find_schema(std::string_view name) const noexcept;
  [[nodiscard]] const Operation* find_operation(std::string_view operation_id) const noexcept;
  [[nodiscard]] const Operation* find_operation(std::string_view method,
                                                std::string_view path_template) const noexcept;
  [[nodiscard]] const PathItem* find_path(std::string_view path_template) const noexcept;

  [[nodiscard]] const std::vector<Operation>& operations() const noexcept;
  [[nodiscard]] const std::vector<PathItem>& paths() const noexcept;

  [[nodiscard]] ValidationResult validate_schema(std::string_view schema_name, ValueView instance,
                                                 schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_request_body(std::string_view operation_id, std::string_view media_type,
                                                       ValueView instance,
                                                       schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_request_body(std::string_view method, std::string_view path_template,
                                                       std::string_view media_type, ValueView instance,
                                                       schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_response_body(std::string_view operation_id, int status_code,
                                                        std::string_view media_type, ValueView instance,
                                                        schema::ValidationOptions options = {}) const;

  [[nodiscard]] ValidationResult validate_response_body(std::string_view method, std::string_view path_template,
                                                        int status_code, std::string_view media_type,
                                                        ValueView instance,
                                                        schema::ValidationOptions options = {}) const;

 private:
  friend class detail::OpenApiCompiler;

  [[nodiscard]] Result<schema::SchemaId> resolve_schema_target(std::string_view schema_name) const;
  [[nodiscard]] Result<schema::SchemaId> resolve_request_body_target(const Operation* op,
                                                                     std::string_view media_type) const;
  [[nodiscard]] Result<schema::SchemaId> resolve_response_body_target(const Operation* op, int status_code,
                                                                      std::string_view media_type) const;

  std::shared_ptr<const ParsedDocument> root_document_;
  std::vector<std::shared_ptr<const ParsedDocument>> documents_;
  schema::CompiledSchema compiled_schemas_;
  std::string openapi_version_;
  Info info_;
  std::map<std::string, schema::SchemaId, std::less<>> component_schemas_;
  std::vector<Operation> operations_;
  std::vector<PathItem> paths_;
  std::map<std::string, std::size_t, std::less<>> operation_by_id_;
  std::map<std::string, std::size_t, std::less<>> path_by_template_;
};

}  // namespace oascpp::openapi
