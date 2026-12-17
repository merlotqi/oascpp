/**
 * @file validator_object.cpp
 * @brief Object assertions: size, required, and the member applicators.
 *
 * check_object() runs in three stages: the cheap count assertions, one pass over
 * the instance members that applies properties / patternProperties /
 * additionalProperties and records which names each one evaluated, then the
 * required and dependent checks that need the complete member set. The evaluated
 * names are emitted as annotations at the end of check_object, before
 * unevaluatedProperties gets to look at them.
 *
 * `required` is tracked with a bitset that stays on the stack for up to 256
 * names, so presence checking is O(1) per member regardless of how wide the
 * schema is. Both the member pass and the missing pass must produce identical
 * diagnostics, including the access-mode exemption for readOnly/writeOnly.
 */

#include <cstdint>
#include <oascpp/detail/small_vector.hpp>
#include <string_view>
#include <vector>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {

// Binary-searches only when the run is long enough to pay off, and relies on the
// compiler having sorted and de-duplicated `required` (see compile_name_run).
// Returns run.count to mean "absent", so callers compare against that rather than
// against a sentinel id.
std::uint32_t ValidationRun::find_required_index(const CompiledSchema& schema, const SchemaRun& run,
                                                 std::string_view key) noexcept {
  if (run.count <= 8) {
    for (std::uint32_t index = 0; index < run.count; ++index) {
      if (schema.name(schema.name_at(run, index)) == key) {
        return index;
      }
    }
    return run.count;
  }
  std::uint32_t low = 0;
  std::uint32_t high = run.count;
  while (low < high) {
    const std::uint32_t mid = low + (high - low) / 2;
    const std::string_view entry_name = schema.name(schema.name_at(run, mid));
    if (entry_name == key) {
      return mid;
    }
    if (entry_name < key) {
      low = mid + 1;
    } else {
      high = mid;
    }
  }
  return run.count;
}

bool ValidationRun::schema_has_access_flag(SchemaId id, std::string_view access_keyword,
                                           std::size_t depth) const noexcept {
  if (depth > 32 || !schema_.contains(id)) {
    return false;
  }
  const ValueView flag = schema_.keyword_value(id, access_keyword);
  if (flag.valid() && flag.is_boolean() && flag.as_boolean()) {
    return true;
  }
  const SchemaNode& node = schema_.node(id);
  if (node.ref != no_schema && schema_has_access_flag(node.ref, access_keyword, depth + 1)) {
    return true;
  }
  // OpenAPI commonly wraps a $ref in allOf to attach a description; the access
  // marker on the referenced schema still applies to the wrapper.
  for (std::uint32_t index = 0; index < node.all_of.count; ++index) {
    if (schema_has_access_flag(schema_.subschema_at(node.all_of, index), access_keyword, depth + 1)) {
      return true;
    }
  }
  if (node.any_of.count > 0) {
    bool all_marked = true;
    for (std::uint32_t index = 0; index < node.any_of.count; ++index) {
      if (!schema_has_access_flag(schema_.subschema_at(node.any_of, index), access_keyword, depth + 1)) {
        all_marked = false;
        break;
      }
    }
    if (all_marked) {
      return true;
    }
  }
  if (node.one_of.count > 0) {
    bool all_marked = true;
    for (std::uint32_t index = 0; index < node.one_of.count; ++index) {
      if (!schema_has_access_flag(schema_.subschema_at(node.one_of, index), access_keyword, depth + 1)) {
        all_marked = false;
        break;
      }
    }
    if (all_marked) {
      return true;
    }
  }
  return false;
}

bool ValidationRun::property_has_access_flag(const SchemaNode& node, std::string_view prop_name,
                                             std::string_view access_keyword) const noexcept {
  if (!has_keyword(node.present, Keyword::properties)) {
    return false;
  }
  const SchemaId id = find_property(node.properties, prop_name);
  return id != no_schema && schema_has_access_flag(id, access_keyword, 0);
}

bool ValidationRun::check_object(const SchemaNode& node, ValueView instance, bool record_errors,
                                 bool& pattern_properties_unavailable) {
  if (!instance.is_object()) {
    return true;
  }
  const bool collecting = collect_annotations();
  const std::size_t size = instance.size();
  bool ok = true;
  if (has_keyword(node.present, Keyword::min_properties) && size < node.min_properties) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::object_min_properties, "object has too few properties",
          "properties >= " + std::to_string(node.min_properties), std::to_string(size));
    }
    ok = false;
  }
  if (has_keyword(node.present, Keyword::max_properties) && size > node.max_properties) {
    if (record_errors) {
      add(true, oascpp::schema::SchemaError::object_max_properties, "object has too many properties",
          "properties <= " + std::to_string(node.max_properties), std::to_string(size));
    }
    ok = false;
  }

  const bool has_required = has_keyword(node.present, Keyword::required) && node.required.count > 0;
  // Presence is tracked in a bitset instead of a single 64-bit word. The old
  // 64-name cutoff silently fell back to one linear instance.contains() scan per
  // name, which turned a wide object quadratic (128 required names meant 16k
  // string comparisons). Four inline words cover 256 names without touching the
  // heap; beyond that the vector spills and the path stays O(n log n) because
  // ValueView::find() is indexed for large objects.
  oascpp::detail::SmallVector<std::uint64_t, 4> seen_required;
  std::uint32_t seen_count = 0;
  if (has_required) {
    const std::uint32_t words = (node.required.count + 63u) / 64u;
    for (std::uint32_t index = 0; index < words; ++index) {
      seen_required.push_back(0);
    }
  }

  const bool has_properties = has_keyword(node.present, Keyword::properties);
  const bool has_pattern_keywords = has_keyword(node.present, Keyword::pattern_properties);
  const bool has_pattern_entries = has_pattern_keywords && node.pattern_properties.count != 0;
  const bool has_pattern_properties = has_pattern_entries;

  std::vector<std::string_view> declared_names;
  std::vector<std::string_view> pattern_names;
  std::vector<std::string_view> additional_names;

  for (const ValueView member : instance) {
    const std::string_view name = member.key();
    bool member_patterns_unavailable = false;
    if (has_required && seen_count < node.required.count) {
      const std::uint32_t req_index = find_required_index(schema_, node.required, name);
      if (req_index < node.required.count) {
        const std::uint32_t word = req_index >> 6;
        const std::uint64_t bit = std::uint64_t{1} << (req_index & 63u);
        // A duplicate member name must not count twice towards seen_count.
        if ((seen_required[word] & bit) == 0) {
          seen_required[word] |= bit;
          ++seen_count;
        }
      }
    }
    bool covered = false;
    if (has_properties) {
      const SchemaId declared = find_property(node.properties, name);
      if (declared != no_schema) {
        covered = true;
        if (collecting) {
          declared_names.push_back(name);
        }
        ok = check_member(declared, member, name, record_errors) && ok;
      }
    }
    if (has_pattern_properties) {
      for (std::uint32_t index = 0; index < node.pattern_properties.count; ++index) {
        const MemberEntry& entry = schema_.member_at(node.pattern_properties, index);
        const PatternMatchResult result = evaluate_pattern(entry.regex_id, schema_.key(entry), name);
        if (result == PatternMatchResult::unavailable) {
          member_patterns_unavailable = true;
          pattern_properties_unavailable = true;
          mark_incomplete();
          continue;
        }
        if (result == PatternMatchResult::matched) {
          covered = true;
          if (collecting) {
            pattern_names.push_back(name);
          }
          ok = check_member(entry.schema, member, name, record_errors) && ok;
        }
      }
    }
    if (!covered && !member_patterns_unavailable && has_keyword(node.present, Keyword::additional_properties)) {
      if (collecting) {
        additional_names.push_back(name);
      }
      if ((schema_.node(node.additional_properties).flags & schema_flag_false) != 0) {
        if (record_errors) {
          LocationToken token;
          token.key = name;
          instance_tokens_.push_back(token);
          add(true, oascpp::schema::SchemaError::object_additional_property, "additional property is not allowed",
              "no additional properties", "present");
          instance_tokens_.pop_back();
        }
        ok = false;
      } else {
        ok = check_member(node.additional_properties, member, name, record_errors) && ok;
      }
    }
  }

  if (has_required && seen_count != node.required.count) {
    for (std::uint32_t index = 0; index < node.required.count; ++index) {
      if ((seen_required[index >> 6] & (std::uint64_t{1} << (index & 63u))) != 0) {
        continue;
      }
      const std::string_view name = schema_.name(schema_.name_at(node.required, index));
      // In one exchange direction a readOnly/writeOnly property is not
      // expected from the peer, so it cannot be a missing required field.
      if (options_.access_mode == AccessMode::request && property_has_access_flag(node, name, "readOnly")) {
        continue;
      }
      if (options_.access_mode == AccessMode::response && property_has_access_flag(node, name, "writeOnly")) {
        continue;
      }
      if (record_errors) {
        LocationToken token;
        token.key = name;
        instance_tokens_.push_back(token);
        add(true, oascpp::schema::SchemaError::object_required, "required property is missing", "present", "missing");
        instance_tokens_.pop_back();
      }
      ok = false;
    }
  }

  if (collecting) {
    // One annotation per applicator, carrying the names it evaluated. Emitted
    // after the member loop so a single vector move covers the whole object, and
    // skipped when empty so unevaluatedProperties has nothing to scan.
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
      // propertyNames validates the name itself as a string instance, not the
      // member value, through the shared scratch-document path.
      const ValueView name_instance = make_string_view(name);
      ok = check_member(node.property_names, name_instance, name, record_errors) && ok;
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
          if (record_errors) {
            LocationToken token;
            token.key = name;
            instance_tokens_.push_back(token);
            add(true, oascpp::schema::SchemaError::object_dependent_required,
                "property required by dependentRequired is missing", "present", "missing");
            instance_tokens_.pop_back();
          }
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
      ok = check(schema_.subschema_at(entry.run, 0), instance, record_errors) && ok;
    }
  }

  return ok;
}

}  // namespace detail
}  // namespace oascpp::schema
