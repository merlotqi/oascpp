/**
 * @file compiler.hpp
 * @brief Schema compilation options, incremental session, and free entry points.
 *
 * A single ParsedDocument compiles with compile_schema(); callers that share
 * one graph across multiple entry points (such as OpenAPI documents) use
 * SchemaCompileSession. All compiled graphs retain shared ownership of their
 * source documents, so returned CompiledSchema instances never dangle.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <oascpp/error.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/dialect.hpp>
#include <oascpp/schema/error.hpp>
#include <oascpp/schema/registry.hpp>
#include <oascpp/value.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace oascpp::schema {

namespace detail {
struct SessionImpl;
}  // namespace detail

class SchemaCompiler;

/** @brief Vocabulary whose keywords are captured as annotations, never validated. */
struct ExtensionVocabulary {
  std::string uri;
  std::vector<std::string> keywords;
};

/** @brief Limits and injection seams for schema compilation. */
struct CompileOptions {
  Dialect dialect = Dialect::draft2020_12;
  // Dialect for resources that declare no $schema. This is the hook for the
  // OpenAPI 3.1 jsonSchemaDialect field. auto_detect here means "inherit from
  // the enclosing resource, else fall back to dialect".
  Dialect default_dialect = Dialect::auto_detect;
  std::size_t max_schemas = std::size_t{1} << 20;
  std::size_t max_documents = 1024;
  std::size_t max_depth = 256;

  // Optional pre-registered documents, consulted before document_loader.
  const SchemaRegistry* registry = nullptr;
  // Synchronous, zero-I/O seam for external documents the compiler has not seen.
  DocumentLoader document_loader;
  // Base URI assumed for the root document when it has no absolute `$id`.
  std::string base_uri;
  // Registered extension vocabularies, after the built-in OAS 3.1 base one.
  std::vector<ExtensionVocabulary> extension_vocabularies;
};

/**
 * @brief Incremental compiler that shares one memoised graph across entry points.
 * @note A $ref targeting an already-registered entry reuses that exact node.
 */
class SchemaCompileSession {
 public:
  explicit SchemaCompileSession(std::shared_ptr<const ParsedDocument> root_document,
                                CompileOptions options = CompileOptions());
  explicit SchemaCompileSession(ParsedDocument root_document, CompileOptions options = CompileOptions());

  ~SchemaCompileSession();
  SchemaCompileSession(SchemaCompileSession&&) noexcept;
  SchemaCompileSession& operator=(SchemaCompileSession&&) noexcept;
  SchemaCompileSession(const SchemaCompileSession&) = delete;
  SchemaCompileSession& operator=(const SchemaCompileSession&) = delete;

  /** @brief Registers @p document under @p uri; returns its document index. */
  [[nodiscard]] Result<std::uint32_t> add_document(std::string_view uri,
                                                   std::shared_ptr<const ParsedDocument> document);

  /**
   * @brief Compiles the schema at @p location and registers it as an entry point.
   * @note Registering the same location twice returns the same SchemaId.
   */
  [[nodiscard]] Result<SchemaId> add_entry(DocumentRef location);

  /** @brief Resolves @p reference against @p base_uri and registers the target as an entry. */
  [[nodiscard]] Result<SchemaId> add_entry_by_reference(std::string_view reference, std::string_view base_uri);

  /** @brief Finalizes the graph; the session must not be used afterwards. */
  [[nodiscard]] Result<CompiledSchema> finish() &&;

 private:
  friend class SchemaCompiler;

  void start(ValueView root);
  void ensure_started();
  [[nodiscard]] Result<SchemaId> adopt(SchemaId id);

  std::unique_ptr<detail::SessionImpl> impl_;
};

/**
 * @brief Compiles @p root inside @p document into an owning immutable graph.
 * @note The returned CompiledSchema shares ownership of @p document.
 */
[[nodiscard]] Result<CompiledSchema> compile_schema(std::shared_ptr<const ParsedDocument> document, ValueView root,
                                                    const CompileOptions& options = CompileOptions());

/**
 * @brief Compiles @p document's root into an owning immutable graph.
 */
[[nodiscard]] Result<CompiledSchema> compile_schema(ParsedDocument document,
                                                    const CompileOptions& options = CompileOptions());

}  // namespace oascpp::schema
