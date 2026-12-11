#include <string_view>
#include <vector>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {

bool ValidationRun::property_has_access_flag(const SchemaNode& node, std::string_view prop_name,
                                             std::string_view access_keyword) const noexcept {
  if (!has_keyword(node.present, Keyword::properties)) {
    return false;
  }
  SchemaId id = find_property(node.properties, prop_name);
  constexpr std::size_t kMaxRefHops = 32;
  for (std::size_t hop = 0; hop < kMaxRefHops && schema_.contains(id); ++hop) {
    const ValueView flag = schema_.keyword_value(id, access_keyword);
    if (flag.valid() && flag.is_boolean() && flag.as_boolean()) {
      return true;
    }
    const SchemaNode& prop_node = schema_.node(id);
    if (prop_node.ref == no_schema) {
      break;
    }
    id = prop_node.ref;
  }
  return false;
}

bool ValidationRun::check_object(const SchemaNode& node, ValueView instance, ErrorPath* path) {
  if (!instance.is_object()) {
    return true;
  }
  const bool collecting = collect_annotations();
  const std::size_t size = instance.size();
  bool ok = true;
  if (has_keyword(node.present, Keyword::min_properties) && size < node.min_properties) {
    add(path, ErrorCode::object_min_properties, "object has too few properties");
    ok = false;
  }
  if (has_keyword(node.present, Keyword::max_properties) && size > node.max_properties) {
    add(path, ErrorCode::object_max_properties, "object has too many properties");
    ok = false;
  }

  if (has_keyword(node.present, Keyword::required)) {
    for (std::uint32_t index = 0; index < node.required.count; ++index) {
      const std::string_view name = schema_.name(schema_.name_at(node.required, index));
      if (!instance.contains(name)) {
        if (options_.access_mode == AccessMode::request && property_has_access_flag(node, name, "readOnly")) {
          continue;
        }
        if (options_.access_mode == AccessMode::response && property_has_access_flag(node, name, "writeOnly")) {
          continue;
        }
        if (path != nullptr) {
          path->push_key(name);
        }
        add(path, ErrorCode::object_required, "required property is missing");
        if (path != nullptr) {
          path->pop_back();
        }
        ok = false;
      }
    }
  }

  const bool has_properties = has_keyword(node.present, Keyword::properties);
  const bool has_pattern_keywords = has_keyword(node.present, Keyword::pattern_properties);
  const bool has_pattern_properties = has_pattern_keywords && options_.pattern_matcher;
  const bool patterns_unavailable = has_pattern_keywords && !options_.pattern_matcher && size != 0;
  if (patterns_unavailable) {
    result_.mark_incomplete();
  }

  std::vector<std::string_view> declared_names;
  std::vector<std::string_view> pattern_names;
  std::vector<std::string_view> additional_names;

  for (const ValueView member : instance) {
    const std::string_view name = member.key();
    bool covered = false;
    if (has_properties) {
      const SchemaId declared = find_property(node.properties, name);
      if (declared != no_schema) {
        covered = true;
        if (collecting) {
          declared_names.push_back(name);
        }
        ok = check_member(declared, member, name, path) && ok;
      }
    }
    if (has_pattern_properties) {
      for (std::uint32_t index = 0; index < node.pattern_properties.count; ++index) {
        const MemberEntry& entry = schema_.member_at(node.pattern_properties, index);
        if (options_.pattern_matcher(schema_.key(entry), name)) {
          covered = true;
          if (collecting) {
            pattern_names.push_back(name);
          }
          ok = check_member(entry.schema, member, name, path) && ok;
        }
      }
    }
    if (!covered && !patterns_unavailable && has_keyword(node.present, Keyword::additional_properties)) {
      if (collecting) {
        additional_names.push_back(name);
      }
      ok = check_member(node.additional_properties, member, name, path) && ok;
    }
  }

  if (collecting) {
    if (!declared_names.empty()) {
      emit("properties", instance, AnnotationValue(std::move(declared_names)));
    }
    if (!pattern_names.empty()) {
      emit("patternProperties", instance, AnnotationValue(std::move(pattern_names)));
    }
    if (!additional_names.empty()) {
      emit("additionalProperties", instance, AnnotationValue(std::move(additional_names)));
    }
  }

  if (has_keyword(node.present, Keyword::property_names)) {
    for (const ValueView member : instance) {
      const std::string_view name = member.key();
      const ValueView name_instance = make_string_view(name);
      ok = check_member(node.property_names, name_instance, name, path) && ok;
    }
  }

  if (has_keyword(node.present, Keyword::dependent_required)) {
    for (std::uint32_t index = 0; index < node.dependent_required.count; ++index) {
      const DependentEntry& entry = schema_.dependent_at(node.dependent_required, index);
      const std::string_view trigger = schema_.text(entry.key_off, entry.key_len);
      if (!instance.contains(trigger)) {
        continue;
      }
      for (std::uint32_t name_index = 0; name_index < entry.run.count; ++name_index) {
        const std::string_view name = schema_.name(schema_.name_at(entry.run, name_index));
        if (!instance.contains(name)) {
          add(path, ErrorCode::object_dependent_required, "property required by dependentRequired is missing");
          ok = false;
        }
      }
    }
  }

  if (has_keyword(node.present, Keyword::dependent_schemas)) {
    for (std::uint32_t index = 0; index < node.dependent_schemas.count; ++index) {
      const DependentEntry& entry = schema_.dependent_at(node.dependent_schemas, index);
      const std::string_view trigger = schema_.text(entry.key_off, entry.key_len);
      if (!instance.contains(trigger)) {
        continue;
      }
      ok = check(schema_.subschema_at(entry.run, 0), instance, path) && ok;
    }
  }

  return ok;
}

}  // namespace detail
}  // namespace oascpp::schema
