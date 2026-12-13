/**
 * @file compiler_keyword_object_composition.cpp
 * @brief Object applicators, composition, enum/const and metadata capture.
 *
 * The file name covers only the largest group: read_value_keywords() and
 * read_metadata() live here as well, the latter because it is the last thing
 * fill_node() does for every node.
 *
 * Two graph-wide flags are raised from this file, and both exist so the validator
 * can skip work it would otherwise do unconditionally: has_unevaluated_keywords_
 * forces annotation collection even in `flag` output, and has_access_keywords_
 * enables the readOnly/writeOnly scan that access mode needs.
 */

#include "compiler_impl.hpp"

namespace oascpp::schema {

void SchemaCompiler::read_object_keywords(SchemaNode& node, ValueView view) {
  if (failed_) {
    return;
  }
  const bool validation = vocabulary_active(vocab_validation);
  const bool applicator = vocabulary_active(vocab_applicator);

  if (validation) {
    const ValueView min_properties = view.find("minProperties");
    if (min_properties.valid()) {
      if (!read_unsigned(min_properties, "minProperties", node.min_properties)) {
        return;
      }
      node.present |= keyword_bit(Keyword::min_properties);
    }

    const ValueView max_properties = view.find("maxProperties");
    if (max_properties.valid()) {
      if (!read_unsigned(max_properties, "maxProperties", node.max_properties)) {
        return;
      }
      node.present |= keyword_bit(Keyword::max_properties);
    }

    const ValueView required = view.find("required");
    if (required.valid()) {
      node.required = compile_name_run(required, "required");
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::required);
    }

    const ValueView dependent_required = view.find("dependentRequired");
    if (dependent_required.valid()) {
      if (!active_profile().has_dependent_keywords) {
        fail(oascpp::schema::SchemaError::schema_invalid, "dependentRequired is not supported by this dialect");
        return;
      }
      node.dependent_required = compile_dependent_names(dependent_required, "dependentRequired");
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::dependent_required);
    }
  }

  if (applicator) {
    const ValueView properties = view.find("properties");
    if (properties.valid()) {
      node.properties = compile_member_map(properties, "properties");
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::properties);
    }

    const ValueView pattern_properties = view.find("patternProperties");
    if (pattern_properties.valid()) {
      node.pattern_properties = compile_member_map(pattern_properties, "patternProperties");
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::pattern_properties);
    }

    const ValueView additional_properties = view.find("additionalProperties");
    if (additional_properties.valid()) {
      node.additional_properties = compile_schema(additional_properties);
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::additional_properties);
    }

    const ValueView property_names = view.find("propertyNames");
    if (property_names.valid()) {
      node.property_names = compile_schema(property_names);
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::property_names);
    }

    const ValueView dependent_schemas = view.find("dependentSchemas");
    if (dependent_schemas.valid()) {
      if (!active_profile().has_dependent_keywords) {
        fail(oascpp::schema::SchemaError::schema_invalid, "dependentSchemas is not supported by this dialect");
        return;
      }
      node.dependent_schemas = compile_dependent_schemas(dependent_schemas, "dependentSchemas");
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::dependent_schemas);
    }
  }

  const ValueView unevaluated_properties = view.find("unevaluatedProperties");
  if (unevaluated_properties.valid()) {
    if (!active_profile().has_unevaluated) {
      fail(oascpp::schema::SchemaError::schema_invalid, "unevaluatedProperties is not supported by this dialect");
      return;
    }
    if (vocabulary_active(vocab_unevaluated)) {
      node.unevaluated_properties = compile_schema(unevaluated_properties);
      if (failed_) {
        return;
      }
      node.present |= keyword_bit(Keyword::unevaluated_properties);
      // This graph-wide flag forces annotation collection even in flag output
      // mode; unevaluated* needs to see what other branches evaluated.
      schema_.has_unevaluated_keywords_ = true;
    }
  }
}

void SchemaCompiler::read_composition(SchemaNode& node, ValueView view) {
  if (failed_ || !vocabulary_active(vocab_applicator)) {
    return;
  }
  const ValueView all_of = view.find("allOf");
  if (all_of.valid()) {
    node.all_of = compile_schema_run(all_of, "allOf");
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::all_of);
  }

  const ValueView any_of = view.find("anyOf");
  if (any_of.valid()) {
    node.any_of = compile_schema_run(any_of, "anyOf");
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::any_of);
  }

  const ValueView one_of = view.find("oneOf");
  if (one_of.valid()) {
    node.one_of = compile_schema_run(one_of, "oneOf");
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::one_of);
  }

  const ValueView not_schema = view.find("not");
  if (not_schema.valid()) {
    node.not_schema = compile_schema(not_schema);
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::not_schema);
  }

  const ValueView if_schema = view.find("if");
  if (if_schema.valid()) {
    if (!active_profile().has_if_then_else) {
      fail(oascpp::schema::SchemaError::schema_invalid, "if is not supported by this dialect");
      return;
    }
    node.if_schema = compile_schema(if_schema);
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::if_schema);
  }

  const ValueView then_schema = view.find("then");
  if (then_schema.valid()) {
    if (!active_profile().has_if_then_else) {
      fail(oascpp::schema::SchemaError::schema_invalid, "then is not supported by this dialect");
      return;
    }
    node.then_schema = compile_schema(then_schema);
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::then_schema);
  }

  const ValueView else_schema = view.find("else");
  if (else_schema.valid()) {
    if (!active_profile().has_if_then_else) {
      fail(oascpp::schema::SchemaError::schema_invalid, "else is not supported by this dialect");
      return;
    }
    node.else_schema = compile_schema(else_schema);
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::else_schema);
  }
}

void SchemaCompiler::read_value_keywords(SchemaNode& node, ValueView view) {
  if (failed_ || !vocabulary_active(vocab_validation)) {
    return;
  }
  const ValueView enum_values = view.find("enum");
  if (enum_values.valid()) {
    if (!enum_values.is_array()) {
      fail(oascpp::schema::SchemaError::schema_invalid, "enum must be an array");
      return;
    }
    // An empty enum is a legal schema that no instance can satisfy.
    std::vector<DocumentRef> refs;
    refs.reserve(enum_values.size());
    for (const ValueView element : enum_values) {
      refs.push_back(DocumentRef{active_doc_, element.index()});
    }
    node.enum_values.off = static_cast<std::uint32_t>(schema_.values_.size());
    node.enum_values.count = static_cast<std::uint32_t>(refs.size());
    schema_.values_.insert(schema_.values_.end(), refs.begin(), refs.end());
    node.present |= keyword_bit(Keyword::enum_values);
  }

  const ValueView const_value = view.find("const");
  if (const_value.valid()) {
    if (!active_profile().has_const) {
      fail(oascpp::schema::SchemaError::schema_invalid, "const is not supported by this dialect");
      return;
    }
    node.const_value = DocumentRef{active_doc_, const_value.index()};
    node.present |= keyword_bit(Keyword::const_value);
  }
}

void SchemaCompiler::read_metadata(SchemaNode& node, ValueView view) {
  if (failed_) {
    return;
  }
  const bool meta_data = vocabulary_active(vocab_meta_data);
  const bool content = vocabulary_active(vocab_content);

  // Annotations only: captured verbatim so evaluation can hand out zero-copy
  // views instead of copying metadata into the compiled graph. The two lists are
  // split by vocabulary because a resource may enable one and not the other;
  // extension vocabulary keywords are appended last, in registration order.
  static constexpr const char* kMetaDataKeywords[] = {
      "title", "description", "default", "deprecated", "readOnly", "writeOnly", "examples",
  };
  static constexpr const char* kContentKeywords[] = {
      "contentEncoding",
      "contentMediaType",
      "contentSchema",
  };

  std::vector<AnnotationEntry> entries;
  const auto capture = [&](const char* keyword) {
    const ValueView value = view.find(keyword);
    if (!value.valid()) {
      return;
    }
    const std::string_view keyword_view(keyword);
    if (value.is_boolean() && value.as_boolean() && (keyword_view == "readOnly" || keyword_view == "writeOnly")) {
      schema_.has_access_keywords_ = true;
    }
    AnnotationEntry entry;
    append_text(entry.key_off, entry.key_len, keyword);
    entry.value = DocumentRef{active_doc_, value.index()};
    entries.push_back(entry);
  };

  if (meta_data) {
    for (const char* keyword : kMetaDataKeywords) {
      capture(keyword);
    }
  }
  if (content) {
    for (const char* keyword : kContentKeywords) {
      capture(keyword);
    }
  }
  if (active_resource_ < resource_ext_vocabs_.size()) {
    for (const std::size_t index : resource_ext_vocabs_[active_resource_]) {
      if (index >= all_extension_vocabularies_.size()) {
        continue;
      }
      for (const std::string& keyword : all_extension_vocabularies_[index].keywords) {
        capture(keyword.c_str());
      }
    }
  }

  if (entries.empty()) {
    return;
  }
  node.annotations.off = static_cast<std::uint32_t>(schema_.annotation_pool_.size());
  node.annotations.count = static_cast<std::uint32_t>(entries.size());
  schema_.annotation_pool_.insert(schema_.annotation_pool_.end(), entries.begin(), entries.end());
}

}  // namespace oascpp::schema
