/**
 * @file spec_profile.hpp
 * @brief Data-driven feature matrix for OpenAPI 3.0 / 3.1 / 3.2.
 *
 * Version checks in the compiler are expressed as profile queries rather than
 * scattered SpecVersion comparisons, mirroring schema::DialectProfile.
 */

#pragma once

#include <oascpp/openapi/document.hpp>
#include <oascpp/schema/compiler.hpp>

namespace oascpp::openapi::detail {

/**
 * @brief Which document and schema features a specification version accepts.
 * @note paths_required applies to 3.0; webhooks/jsonSchemaDialect/components.pathItems
 *       are 3.1 additions; the remaining allows_* flags are 3.2 additions.
 */
struct SpecProfile {
  SpecVersion version = SpecVersion::openapi_3_1;
  /** @brief Schema dialect for resources with no explicit $schema. */
  schema::Dialect default_schema_dialect = schema::Dialect::openapi31;
  bool paths_required = false;
  bool allows_webhooks = false;
  bool allows_json_schema_dialect = false;
  bool allows_component_path_items = false;
  /** @brief 3.2: components.mediaTypes and $ref on Media Type Objects. */
  bool allows_component_media_types = false;
  /** @brief 3.2: root $self URI. */
  bool allows_self = false;
  /** @brief 3.2: `query` as a Path Item operation. */
  bool allows_query_method = false;
  /** @brief 3.2: additionalOperations map on Path Item Objects. */
  bool allows_additional_operations = false;
  bool allows_media_type_ref = false;
  /** @brief 3.2: itemSchema on Media Type Objects for streaming payloads. */
  bool allows_item_schema = false;
  /** @brief 3.2: `in: querystring` Parameter Object location. */
  bool allows_querystring = false;
};

/** @brief Returns the feature profile for one OpenAPI specification family. */
[[nodiscard]] constexpr SpecProfile profile_for(SpecVersion version) noexcept {
  SpecProfile profile;
  profile.version = version;
  switch (version) {
    case SpecVersion::openapi_3_0:
      // 3.0 uses its own JSON Schema subset and requires a root `paths` object.
      profile.default_schema_dialect = schema::Dialect::openapi30;
      profile.paths_required = true;
      return profile;
    case SpecVersion::openapi_3_1:
      // 3.1 aligns with JSON Schema 2020-12 and adds webhooks and
      // jsonSchemaDialect; paths is optional when components or webhooks exist.
      profile.default_schema_dialect = schema::Dialect::openapi31;
      profile.paths_required = false;
      profile.allows_webhooks = true;
      profile.allows_json_schema_dialect = true;
      profile.allows_component_path_items = true;
      return profile;
    case SpecVersion::openapi_3_2:
      // 3.2 keeps the 3.1 schema dialect and adds $self, query,
      // additionalOperations, reusable media types, itemSchema and querystring.
      profile.default_schema_dialect = schema::Dialect::openapi31;
      profile.paths_required = false;
      profile.allows_webhooks = true;
      profile.allows_json_schema_dialect = true;
      profile.allows_component_path_items = true;
      profile.allows_component_media_types = true;
      profile.allows_self = true;
      profile.allows_query_method = true;
      profile.allows_additional_operations = true;
      profile.allows_media_type_ref = true;
      profile.allows_item_schema = true;
      profile.allows_querystring = true;
      return profile;
  }
  return profile;
}

}  // namespace oascpp::openapi::detail
