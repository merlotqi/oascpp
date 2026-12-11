#pragma once

#include <oascpp/openapi/document.hpp>
#include <oascpp/schema/compiler.hpp>

namespace oascpp::openapi::detail {

struct SpecProfile {
  SpecVersion version = SpecVersion::openapi_3_1;
  schema::Dialect default_schema_dialect = schema::Dialect::openapi31;
  bool paths_required = false;
  bool allows_webhooks = false;
  bool allows_json_schema_dialect = false;
  bool allows_component_path_items = false;
  bool allows_component_media_types = false;
  bool allows_self = false;
  bool allows_query_method = false;
  bool allows_additional_operations = false;
  bool allows_media_type_ref = false;
  bool allows_item_schema = false;
  bool allows_querystring = false;
};

[[nodiscard]] constexpr SpecProfile profile_for(SpecVersion version) noexcept {
  SpecProfile profile;
  profile.version = version;
  switch (version) {
    case SpecVersion::openapi_3_0:
      profile.default_schema_dialect = schema::Dialect::openapi30;
      profile.paths_required = true;
      return profile;
    case SpecVersion::openapi_3_1:
      profile.default_schema_dialect = schema::Dialect::openapi31;
      profile.paths_required = false;
      profile.allows_webhooks = true;
      profile.allows_json_schema_dialect = true;
      profile.allows_component_path_items = true;
      return profile;
    case SpecVersion::openapi_3_2:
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
