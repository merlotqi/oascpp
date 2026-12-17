/**
 * @file compiler_dialect.cpp
 * @brief Per-resource dialect and vocabulary resolution.
 *
 * The precedence chain is fixed and documented as D3 in
 * docs/superpowers/specs/2026-12-11-schema-foundations-for-api-backends-design.md:
 * a declared $schema wins, otherwise the enclosing resource's dialect is
 * inherited, otherwise CompileOptions::default_dialect, otherwise
 * CompileOptions::dialect, otherwise 2020-12.
 *
 * A custom meta-schema is treated as 2020-12 and its $vocabulary decides which
 * keyword families are active. An unknown vocabulary that is declared required
 * fails the compile; an unknown optional one is ignored, which is what the
 * specification asks for.
 */

#include <algorithm>
#include <utility>

#include "../../detail/uri.hpp"
#include "compiler_impl.hpp"

namespace oascpp::schema {

void SchemaCompiler::resolve_resource_dialect(ResourceId id, ValueView resource_root, ResourceId enclosing_resource,
                                              std::string_view uri) {
  if (failed_) {
    return;
  }

  Dialect dialect = Dialect::auto_detect;
  std::uint16_t vocabularies = 0;
  bool custom_meta = false;

  const ValueView declared = resource_root.is_object() ? resource_root.find("$schema") : ValueView();
  if (declared.valid() && declared.is_string()) {
    const std::string_view meta = declared.as_string();
    if (meta == "https://json-schema.org/draft/2020-12/schema" ||
        meta == "http://json-schema.org/draft/2020-12/schema") {
      dialect = Dialect::draft2020_12;
    } else if (meta == "https://spec.openapis.org/oas/3.1/dialect/base") {
      dialect = Dialect::openapi31;
    } else if (meta == "https://json-schema.org/draft/2019-09/schema") {
      dialect = Dialect::draft2019_09;
    } else if (meta == "http://json-schema.org/draft-07/schema#") {
      dialect = Dialect::draft7;
    } else if (meta.rfind("https://spec.openapis.org/oas/", 0) == 0 && meta.find("/schema/") != std::string_view::npos) {
      // An OpenAPI document root may carry `$schema` pointing at the OpenAPI
      // meta-schema (for editor validation). That is not a JSON Schema dialect
      // declaration, so ignore it and fall through to default_dialect.
    } else {
      custom_meta = true;
    }
  }

  bool inherit_extensions = false;
  if (dialect == Dialect::auto_detect && !custom_meta) {
    if (enclosing_resource != no_resource && enclosing_resource < schema_.resources_.size()) {
      // A resource without its own $schema speaks the dialect of the resource
      // that lexically contains it. The vocabulary set travels with the dialect:
      // inheriting one without the other would activate keywords the enclosing
      // resource never declared.
      dialect = schema_.resources_[enclosing_resource].dialect;
      vocabularies = schema_.resources_[enclosing_resource].vocabularies;
      inherit_extensions = true;
    } else if (options_.default_dialect != Dialect::auto_detect) {
      dialect = options_.default_dialect;
    } else {
      dialect = options_.dialect == Dialect::auto_detect ? Dialect::draft2020_12 : options_.dialect;
    }
  }

  if (custom_meta) {
    // A custom meta-schema is a 2020-12 schema whose $vocabulary decides which
    // keywords are active.
    dialect = Dialect::draft2020_12;
    vocabularies = default_vocabularies(dialect);
    if (!read_meta_schema_vocabularies(id, declared.as_string(), vocabularies)) {
      return;
    }
  }
  if (vocabularies == 0) {
    vocabularies = default_vocabularies(dialect);
  }

  const DialectProfile profile = profile_for(dialect);
  if (!profile.supported) {
    fail(oascpp::schema::SchemaError::unsupported_dialect, "unsupported dialect for resource " + std::string(uri));
    return;
  }

  if (schema_.resource_profiles_.size() <= id) {
    schema_.resource_profiles_.resize(id + 1);
  }
  schema_.resources_[id].dialect = dialect;
  schema_.resources_[id].vocabularies = vocabularies;
  schema_.resource_profiles_[id] = profile;

  // Extension activations follow the resource's dialect and $vocabulary. A
  // resource without its own $schema inherits them from its enclosing resource.
  if (resource_ext_vocabs_.size() <= id) {
    resource_ext_vocabs_.resize(id + 1);
  }
  if (inherit_extensions && enclosing_resource < resource_ext_vocabs_.size()) {
    resource_ext_vocabs_[id] = resource_ext_vocabs_[enclosing_resource];
  }
  if (dialect == Dialect::openapi31 || dialect == Dialect::openapi30) {
    activate_extension_vocabulary(id, 0);
  }
}

void SchemaCompiler::activate_extension_vocabulary(ResourceId id, std::size_t index) {
  if (index >= all_extension_vocabularies_.size()) {
    return;
  }
  if (resource_ext_vocabs_.size() <= id) {
    resource_ext_vocabs_.resize(id + 1);
  }
  std::vector<std::size_t>& active = resource_ext_vocabs_[id];
  if (std::find(active.begin(), active.end(), index) == active.end()) {
    active.push_back(index);
  }
}

bool SchemaCompiler::read_meta_schema_vocabularies(ResourceId id, std::string_view uri,
                                                   std::uint16_t& out_vocabularies) {
  const std::string canonical = oascpp::detail::canonical_uri(uri);
  std::shared_ptr<const ParsedDocument> meta;
  if (options_.registry != nullptr) {
    meta = options_.registry->find(canonical);
  }
  if (meta == nullptr && options_.document_loader) {
    Result<std::shared_ptr<const ParsedDocument>> loaded = options_.document_loader(canonical);
    if (loaded) {
      meta = std::move(loaded.value());
    }
  }
  if (meta == nullptr) {
    fail(oascpp::schema::SchemaError::unsupported_dialect, "cannot resolve $schema: " + std::string(uri));
    return false;
  }

  const ValueView meta_root = meta->root();
  const ValueView vocabulary = meta_root.is_object() ? meta_root.find("$vocabulary") : ValueView();
  if (!vocabulary.valid() || !vocabulary.is_object()) {
    // No $vocabulary means "the defaults of the dialect apply"; out_vocabularies
    // is left untouched so the caller keeps what it seeded.
    return true;
  }

  std::uint16_t active = 0;
  for (const ValueView member : vocabulary) {
    const std::uint16_t bit = vocabulary_bit(member.key());
    const bool required = member.is_boolean() && member.as_boolean();
    if (bit == vocab_none) {
      // It may be a registered annotation-only extension vocabulary. A required
      // one that is registered is accepted; an unregistered required one fails.
      bool registered = false;
      for (std::size_t index = 0; index < all_extension_vocabularies_.size(); ++index) {
        if (all_extension_vocabularies_[index].uri == member.key()) {
          activate_extension_vocabulary(id, index);
          registered = true;
          break;
        }
      }
      if (!registered && required) {
        fail(oascpp::schema::SchemaError::unsupported_dialect,
             "unknown required vocabulary: " + std::string(member.key()));
        return false;
      }
      continue;
    }
    active |= bit;
  }
  out_vocabularies = active;
  return true;
}

}  // namespace oascpp::schema
