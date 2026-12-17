/**
 * @file compiler.cpp
 * @brief Entry point and validation phase of the OpenAPI lowering.
 *
 * The work is split across three phases, and the split is forced by construction
 * order rather than chosen for tidiness:
 *
 *   1. detection (the anonymous helpers below) guesses a SpecProfile and the
 *      default schema dialect from the raw document, reporting nothing;
 *   2. Document::compile() constructs the compiler with those guesses, because
 *      the schema session is a member and needs a dialect before it exists;
 *   3. compile() re-reads `openapi`, replaces the guessed profile with the exact
 *      one, and validates every root field against it.
 *
 * So a wrong or missing version is reported in phase 3, but the schema session
 * already speaks a plausible dialect by then. Detection must therefore never
 * fail: it falls back to 3.1 and lets compile() produce the real error.
 */

#include <cstddef>
#include <memory>
#include <oascpp/openapi/document.hpp>
#include <string>
#include <string_view>
#include <utility>

#include "../detail/uri.hpp"
#include "detail/compiler_state.hpp"

namespace oascpp::openapi::detail {

namespace {

bool starts_with(std::string_view text, std::string_view prefix) noexcept {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

bool is_valid_patch_suffix(std::string_view rest) noexcept {
  const std::size_t sep = rest.find_first_of("-+");
  const std::string_view patch = sep == std::string_view::npos ? rest : rest.substr(0, sep);
  if (patch.empty()) {
    return false;
  }
  for (const char ch : patch) {
    if (ch < '0' || ch > '9') {
      return false;
    }
  }
  return true;
}

Result<SpecVersion> parse_openapi_version(std::string_view version) {
  // Only 3.0.x / 3.1.x / 3.2.x are recognised; the patch component must be
  // digits and may carry a '-'/'+' suffix.
  if (starts_with(version, "3.0.")) {
    if (!is_valid_patch_suffix(version.substr(4))) {
      return Error{CoreError::invalid_value, "invalid OpenAPI version: " + std::string(version)};
    }
    return SpecVersion::openapi_3_0;
  }
  if (starts_with(version, "3.1.")) {
    if (!is_valid_patch_suffix(version.substr(4))) {
      return Error{CoreError::invalid_value, "invalid OpenAPI version: " + std::string(version)};
    }
    return SpecVersion::openapi_3_1;
  }
  if (starts_with(version, "3.2.")) {
    if (!is_valid_patch_suffix(version.substr(4))) {
      return Error{CoreError::invalid_value, "invalid OpenAPI version: " + std::string(version)};
    }
    return SpecVersion::openapi_3_2;
  }
  return Error{oascpp::schema::SchemaError::unsupported_dialect,
               "OpenAPI 3.0, 3.1, or 3.2 is required; found: " + std::string(version)};
}

SpecProfile detect_spec_profile(ValueView root) {
  if (root.valid() && root.is_object()) {
    const ValueView openapi_val = root.find("openapi");
    if (openapi_val.valid() && openapi_val.is_string()) {
      const Result<SpecVersion> parsed = parse_openapi_version(openapi_val.as_string());
      if (parsed) {
        return profile_for(parsed.value());
      }
    }
  }
  // Detection only picks a profile; compile() re-checks the openapi field and
  // reports a missing or malformed version as a real error.
  return profile_for(SpecVersion::openapi_3_1);
}

Result<schema::Dialect> detect_default_dialect(ValueView root, const SpecProfile& profile) {
  if (!root.valid() || !root.is_object()) {
    return profile.default_schema_dialect;
  }
  if (!profile.allows_json_schema_dialect) {
    return profile.default_schema_dialect;
  }
  const ValueView dialect_val = root.find("jsonSchemaDialect");
  if (!dialect_val.valid()) {
    return profile.default_schema_dialect;
  }
  if (!dialect_val.is_string()) {
    return Error{CoreError::invalid_type, "jsonSchemaDialect must be a string"};
  }
  const std::string_view dialect_uri = dialect_val.as_string();
  if (dialect_uri == "https://json-schema.org/draft/2020-12/schema" ||
      dialect_uri == "http://json-schema.org/draft/2020-12/schema") {
    return schema::Dialect::draft2020_12;
  }
  if (dialect_uri == "https://spec.openapis.org/oas/3.1/dialect/base") {
    return schema::Dialect::openapi31;
  }
  return Error{oascpp::schema::SchemaError::unsupported_dialect,
               "unsupported jsonSchemaDialect: " + std::string(dialect_uri)};
}

// $self (3.2) establishes the document base URI; when both are supplied it is
// resolved against the caller's base URI, not the other way round.
std::string compute_effective_base_uri(ValueView root, const SpecProfile& profile, const CompileOptions& options) {
  if (profile.allows_self && root.valid() && root.is_object()) {
    const ValueView self_val = root.find("$self");
    if (self_val.valid() && self_val.is_string() && !self_val.as_string().empty()) {
      return oascpp::detail::canonical_uri(oascpp::detail::resolve_uri(options.base_uri, self_val.as_string()));
    }
  }
  return oascpp::detail::canonical_uri(options.base_uri);
}

// Dialect::auto_detect is forced here even when the caller passed a concrete
// dialect: the OpenAPI layer's contract is that a per-resource `$schema` always
// wins, and default_dialect is what a resource without one inherits.
schema::CompileOptions make_schema_compile_options(schema::Dialect default_dialect, const CompileOptions& options,
                                                   const std::string& effective_base_uri) {
  schema::CompileOptions schema_opts;
  schema_opts.dialect = schema::Dialect::auto_detect;
  schema_opts.default_dialect = default_dialect;
  schema_opts.registry = options.registry;
  schema_opts.document_loader = options.document_loader;
  schema_opts.base_uri = effective_base_uri;
  schema_opts.extension_vocabularies = options.extension_vocabularies;
  schema_opts.max_schemas = options.max_schemas;
  schema_opts.max_documents = options.max_documents;
  schema_opts.max_depth = options.max_depth;
  return schema_opts;
}

}  // namespace

OpenApiCompiler::OpenApiCompiler(std::shared_ptr<const ParsedDocument> root_doc, CompileOptions options,
                                 SpecProfile profile, Result<schema::Dialect> default_dialect,
                                 std::string effective_base_uri)
    : root_doc_(std::move(root_doc)),
      options_(std::move(options)),
      profile_(profile),
      default_dialect_(std::move(default_dialect)),
      session_(root_doc_, make_schema_compile_options(
                              default_dialect_.has_value() ? default_dialect_.value() : profile_.default_schema_dialect,
                              options_, effective_base_uri)) {
  docs_.push_back(root_doc_.get());
  owned_docs_.push_back(root_doc_);
  doc_uris_.push_back(std::move(effective_base_uri));
  if (!doc_uris_[0].empty()) {
    doc_by_uri_.emplace(doc_uris_[0], 0u);
  }
}

Result<schema::SchemaId> OpenApiCompiler::add_schema_entry(schema::DocumentRef ref) {
  has_schema_entries_ = true;
  return session_.add_entry(ref);
}

Result<Document> OpenApiCompiler::compile() {
  const ValueView root = root_doc_->root();
  if (!root.valid() || !root.is_object()) {
    return Error{CoreError::invalid_type, "OpenAPI document root must be an object"};
  }

  // Validate openapi version field.
  const ValueView openapi_val = root.find("openapi");
  if (!openapi_val.valid()) {
    return Error{CoreError::missing_field, "missing required field: openapi"};
  }
  if (!openapi_val.is_string()) {
    return Error{CoreError::invalid_value, "openapi field must be a string"};
  }
  const std::string_view version = openapi_val.as_string();
  const Result<SpecVersion> parsed_version = parse_openapi_version(version);
  if (!parsed_version) {
    return parsed_version.error();
  }
  const SpecVersion spec_version = parsed_version.value();
  profile_ = profile_for(spec_version);
  doc_.spec_version_ = spec_version;
  doc_.openapi_version_ = std::string(version);

  // Validate optional $self (OpenAPI 3.2+).
  const ValueView self_val = root.find("$self");
  if (self_val.valid()) {
    if (!profile_.allows_self) {
      return Error{CoreError::unexpected_field, "$self is not supported in OpenAPI " + std::string(version)};
    }
    if (!self_val.is_string()) {
      return Error{CoreError::invalid_type, "$self must be a string"};
    }
    if (self_val.as_string().empty()) {
      return Error{CoreError::invalid_value, "$self must not be empty"};
    }
    if (oascpp::detail::has_uri_fragment(self_val.as_string())) {
      return Error{CoreError::invalid_value, "$self must not contain a URI fragment"};
    }
  }

  // Validate optional jsonSchemaDialect (OpenAPI 3.1+).
  if (!profile_.allows_json_schema_dialect) {
    if (root.find("jsonSchemaDialect").valid()) {
      return Error{CoreError::unexpected_field,
                   "jsonSchemaDialect is not supported in OpenAPI " + std::string(version)};
    }
  } else if (!default_dialect_) {
    return default_dialect_.error();
  }

  // Validate info object.
  const ValueView info_val = root.find("info");
  if (!info_val.valid()) {
    return Error{CoreError::missing_field, "missing required field: info"};
  }
  if (!info_val.is_object()) {
    return Error{CoreError::invalid_type, "info field must be an object"};
  }
  const ValueView title_val = info_val.find("title");
  if (!title_val.valid()) {
    return Error{CoreError::missing_field, "missing required field: info.title"};
  }
  if (!title_val.is_string()) {
    return Error{CoreError::invalid_type, "info.title must be a string"};
  }
  const ValueView info_ver_val = info_val.find("version");
  if (!info_ver_val.valid()) {
    return Error{CoreError::missing_field, "missing required field: info.version"};
  }
  if (!info_ver_val.is_string()) {
    return Error{CoreError::invalid_type, "info.version must be a string"};
  }
  auto info_summary = read_optional_string(info_val, "summary");
  if (!info_summary) {
    return info_summary.error();
  }
  auto info_description = read_optional_string(info_val, "description");
  if (!info_description) {
    return info_description.error();
  }
  doc_.info_.title = std::string(title_val.as_string());
  doc_.info_.version = std::string(info_ver_val.as_string());
  doc_.info_.summary = std::move(info_summary.value());
  doc_.info_.description = std::move(info_description.value());
  doc_.info_.source = schema::DocumentRef{0, info_val.index()};

  // 3.0 requires `paths`; 3.1+ accept any one of paths, components or webhooks.
  // Version-gated fields such as webhooks are rejected by the profile checks below.
  // Validate root-level paths / components / webhooks according to spec profile.
  const ValueView paths_val = root.find("paths");
  const ValueView components_val = root.find("components");
  const ValueView webhooks_val = root.find("webhooks");
  if (!profile_.allows_webhooks && webhooks_val.valid()) {
    return Error{CoreError::unexpected_field, "webhooks is not supported in OpenAPI " + std::string(version)};
  }
  if (profile_.paths_required) {
    if (!paths_val.valid()) {
      return Error{CoreError::missing_field, "missing required field: paths"};
    }
    if (!paths_val.is_object()) {
      return Error{CoreError::invalid_type, "paths must be an object"};
    }
  } else {
    if (!paths_val.valid() && !components_val.valid() && !webhooks_val.valid()) {
      return Error{CoreError::missing_field,
                   "OpenAPI document must contain at least one of paths, components, or webhooks"};
    }
    if (webhooks_val.valid() && !webhooks_val.is_object()) {
      return Error{CoreError::invalid_type, "webhooks must be an object"};
    }
  }

  // Register component schemas before path-related schemas: every entry shares
  // one memoised graph, so inline $refs can reuse those component nodes, and
  // find_schema() can answer before any path is lowered.
  // Compile components.schemas.
  if (components_val.valid()) {
    if (!components_val.is_object()) {
      return Error{CoreError::invalid_type, "components must be an object"};
    }
    if (!profile_.allows_component_path_items && components_val.find("pathItems").valid()) {
      return Error{CoreError::unexpected_field,
                   "components.pathItems is not supported in OpenAPI " + std::string(version)};
    }
    if (!profile_.allows_component_media_types && components_val.find("mediaTypes").valid()) {
      return Error{CoreError::unexpected_field,
                   "components.mediaTypes is not supported in OpenAPI " + std::string(version)};
    }
    const ValueView schemas_val = components_val.find("schemas");
    if (schemas_val.valid()) {
      if (!schemas_val.is_object()) {
        return Error{CoreError::invalid_type, "components.schemas must be an object"};
      }
      for (const ValueView member : schemas_val) {
        const Result<schema::SchemaId> id = add_schema_entry(schema::DocumentRef{0, member.index()});
        if (!id) {
          return id.error();
        }
        doc_.component_schemas_[std::string(member.key())] = id.value();
      }
    }
  }

  // Compile paths.
  if (paths_val.valid()) {
    if (!paths_val.is_object()) {
      return Error{CoreError::invalid_type, "paths must be an object"};
    }
    for (const ValueView path_member : paths_val) {
      // Specification extensions (x-*) are allowed on the Paths Object.
      if (path_member.key().size() >= 2 && path_member.key()[0] == 'x' && path_member.key()[1] == '-') {
        continue;
      }
      const Result<void> status = compile_path_item(path_member);
      if (!status) {
        return status.error();
      }
    }
  }

  // Compile webhooks (OpenAPI 3.1+): each entry is a Path Item whose operations
  // are discoverable by operationId and whose schemas join the shared graph.
  if (webhooks_val.valid()) {
    if (!webhooks_val.is_object()) {
      return Error{CoreError::invalid_type, "webhooks must be an object"};
    }
    for (const ValueView hook_member : webhooks_val) {
      if (hook_member.key().size() >= 2 && hook_member.key()[0] == 'x' && hook_member.key()[1] == '-') {
        continue;
      }
      const Result<void> status = compile_path_item(hook_member, true);
      if (!status) {
        return status.error();
      }
    }
  }

  // Only finish after all component, parameter, body and response entries have
  // been registered; finish() drains deferred $ref resolution, so calling it
  // earlier would turn a reference to a later path into a hard error.
  // Finalize schema compilation session if any schemas were registered.
  if (has_schema_entries_) {
    Result<schema::CompiledSchema> compiled = std::move(session_).finish();
    if (!compiled) {
      return compiled.error();
    }
    doc_.compiled_schemas_ = std::move(compiled.value());
  }

  doc_.validation_none_ = options_.validation_options;
  doc_.validation_request_ = options_.validation_options;
  if (doc_.validation_request_.access_mode == schema::AccessMode::none) {
    doc_.validation_request_.access_mode = schema::AccessMode::request;
  }
  doc_.validation_response_ = options_.validation_options;
  if (doc_.validation_response_.access_mode == schema::AccessMode::none) {
    doc_.validation_response_.access_mode = schema::AccessMode::response;
  }
  doc_.default_decode_options_ = options_.decode_options;

  doc_.root_document_ = std::move(root_doc_);
  doc_.documents_ = std::move(owned_docs_);
  return std::move(doc_);
}

}  // namespace oascpp::openapi::detail

namespace oascpp::openapi {

Result<Document> Document::compile(ParsedDocument document, CompileOptions options) {
  auto root_doc = std::make_shared<const ParsedDocument>(std::move(document));
  const detail::SpecProfile profile = detail::detect_spec_profile(root_doc->root());
  Result<schema::Dialect> default_dialect = detail::detect_default_dialect(root_doc->root(), profile);
  std::string effective_base_uri = detail::compute_effective_base_uri(root_doc->root(), profile, options);
  detail::OpenApiCompiler compiler(std::move(root_doc), std::move(options), profile, std::move(default_dialect),
                                   std::move(effective_base_uri));
  return compiler.compile();
}

}  // namespace oascpp::openapi
