#pragma once

#include <cstdint>
#include <memory>
#include <oascpp/openapi/document.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "spec_profile.hpp"

namespace oascpp::openapi::detail {

Result<std::string> read_optional_string(ValueView obj, std::string_view field_name);
Result<bool> read_optional_bool(ValueView obj, std::string_view field_name, bool default_value = false);

class OpenApiCompiler {
 public:
  OpenApiCompiler(std::shared_ptr<const ParsedDocument> root_doc, CompileOptions options, SpecProfile profile,
                  Result<schema::Dialect> default_dialect, std::string effective_base_uri);

  Result<Document> compile();

 private:
  Result<schema::SchemaId> add_schema_entry(schema::DocumentRef ref);

  Result<std::uint32_t> load_external_document(const std::string& target_base, std::string_view ref_str);
  Result<void> resolve_ref_object(std::uint32_t doc_index, ValueView obj, std::uint32_t& out_doc, ValueView& out_view);

  Result<Parameter> parse_parameter(std::uint32_t doc_index, ValueView raw);
  Result<std::vector<Parameter>> parse_parameters(std::uint32_t doc_index, ValueView params_val);
  Result<std::vector<MediaType>> parse_content(std::uint32_t doc_index, ValueView content_val);
  Result<RequestBody> parse_request_body(std::uint32_t doc_index, ValueView raw);
  Result<Response> parse_response(std::uint32_t doc_index, std::string_view status, ValueView raw);
  Result<void> compile_path_item(ValueView path_member);

  std::shared_ptr<const ParsedDocument> root_doc_;
  CompileOptions options_;
  SpecProfile profile_;
  Result<schema::Dialect> default_dialect_;
  std::vector<const ParsedDocument*> docs_;
  std::vector<std::shared_ptr<const ParsedDocument>> owned_docs_;
  std::vector<std::string> doc_uris_;
  std::unordered_map<std::string, std::uint32_t> doc_by_uri_;
  schema::SchemaCompileSession session_;
  bool has_schema_entries_ = false;
  Document doc_;
};

}  // namespace oascpp::openapi::detail
