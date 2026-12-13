/**
 * @file compiler_keyword_core.cpp
 * @brief Reference, type and numeric keyword readers.
 *
 * One of three files that split the keyword readers by family rather than by
 * phase. Every reader follows the same contract: read what is present, set the
 * matching Keyword bit in node.present, and on a malformed value call fail() and
 * return with the node half-filled (the whole compiler is discarded on failure).
 *
 * Gating happens on two different levels. active_profile() rejects keywords the
 * dialect does not define at all, which is a hard error. vocabulary_active()
 * skips keywords the resource's meta-schema does not enable, silently, because a
 * disabled vocabulary must not turn a document into an error.
 */

#include "compiler_impl.hpp"

namespace oascpp::schema {

void SchemaCompiler::read_refs(SchemaNode& node, ValueView view) {
  // Read first and in isolation: in draft4/OpenAPI 3.0 a $ref replaces its
  // siblings, so fill_node() returns immediately after this reader in those
  // dialects and never reaches the remaining keyword families.
  if (failed_) {
    return;
  }
  const ValueView ref = view.find("$ref");
  if (ref.valid()) {
    if (!ref.is_string()) {
      fail(oascpp::schema::SchemaError::schema_invalid, "$ref must be a string");
      return;
    }
    node.ref = resolve_reference(ref.as_string(), node.resource_id);
    if (failed_) {
      return;
    }
    node.present |= keyword_bit(Keyword::ref);
  }

  const ValueView dynamic_ref = view.find("$dynamicRef");
  if (dynamic_ref.valid()) {
    if (!active_profile().has_dynamic_ref) {
      fail(oascpp::schema::SchemaError::schema_invalid, "$dynamicRef is not supported by this dialect");
      return;
    }
    if (!dynamic_ref.is_string()) {
      fail(oascpp::schema::SchemaError::schema_invalid, "$dynamicRef must be a string");
      return;
    }
    std::string dynamic_anchor;
    bool dispatch = false;
    node.dynamic_ref = resolve_dynamic_reference(dynamic_ref.as_string(), node.resource_id, dynamic_anchor, dispatch);
    if (failed_) {
      return;
    }
    if (dispatch) {
      node.flags |= schema_flag_dynamic_dispatch;
      append_text(node.dynamic_anchor_off, node.dynamic_anchor_len, dynamic_anchor);
    }
    node.present |= keyword_bit(Keyword::dynamic_ref);
  }
}

void SchemaCompiler::read_type(SchemaNode& node, ValueView view) {
  if (failed_ || !vocabulary_active(vocab_validation)) {
    return;
  }
  const ValueView type = view.find("type");
  if (type.valid()) {
    std::uint8_t bits = 0;
    if (type.is_string()) {
      if (type.as_string() == "null" && !active_profile().allows_null_type) {
        fail(oascpp::schema::SchemaError::schema_invalid,
             "type 'null' is not supported by this dialect; use nullable: true");
        return;
      }
      if (!type_bit(type.as_string(), bits)) {
        return;
      }
    } else if (type.is_array()) {
      if (!active_profile().type_may_be_array) {
        fail(oascpp::schema::SchemaError::schema_invalid, "type arrays are not supported by this dialect");
        return;
      }
      if (type.empty()) {
        fail(oascpp::schema::SchemaError::schema_invalid, "type array must not be empty");
        return;
      }
      for (const ValueView element : type) {
        if (!element.is_string()) {
          fail(oascpp::schema::SchemaError::schema_invalid, "type entries must be strings");
          return;
        }
        std::uint8_t bit = 0;
        if (!type_bit(element.as_string(), bit)) {
          return;
        }
        bits |= bit;
      }
    } else {
      fail(oascpp::schema::SchemaError::schema_invalid, "type must be a string or an array of strings");
      return;
    }
    node.types = bits;
    node.present |= keyword_bit(Keyword::type);
  }

  // OpenAPI 3.0 spelling of "this may also be null".
  const ValueView nullable = view.find("nullable");
  if (nullable.valid() && active_profile().allows_nullable) {
    if (!nullable.is_boolean()) {
      fail(oascpp::schema::SchemaError::schema_invalid, "nullable must be a boolean");
      return;
    }
    // A schema with no `type` already admits null, so nullable only changes
    // schemas that explicitly constrain their types.
    if (nullable.as_boolean() && node.types != 0) {
      node.types |= type_bit_null;
    }
  }
}

void SchemaCompiler::read_numeric(SchemaNode& node, ValueView view) {
  if (failed_ || !vocabulary_active(vocab_validation)) {
    return;
  }
  const ValueView multiple_of = view.find("multipleOf");
  if (multiple_of.valid()) {
    NumberView value;
    if (!read_number(multiple_of, "multipleOf", value)) {
      return;
    }
    if (oascpp::detail::compare_numbers(value, NumberView{}) != oascpp::detail::NumberOrder::greater) {
      fail(oascpp::schema::SchemaError::schema_invalid, "multipleOf must be greater than zero");
      return;
    }
    node.multiple_of = value;
    node.present |= keyword_bit(Keyword::multiple_of);
  }

  const ValueView minimum = view.find("minimum");
  if (minimum.valid()) {
    NumberView value;
    if (!read_number(minimum, "minimum", value)) {
      return;
    }
    node.minimum = value;
    node.present |= keyword_bit(Keyword::minimum);
  }

  const ValueView exclusive_minimum = view.find("exclusiveMinimum");
  if (exclusive_minimum.valid()) {
    if (exclusive_minimum.is_boolean()) {
      if (!active_profile().exclusive_is_boolean) {
        fail(oascpp::schema::SchemaError::schema_invalid, "exclusiveMinimum must be a number in this dialect");
        return;
      }
      // draft4 / OpenAPI 3.0 spelling: a boolean modifier on `minimum`, folded
      // into an exclusive bound so the validator only ever sees the numeric form.
      if (exclusive_minimum.as_boolean()) {
        if (!has_keyword(node.present, Keyword::minimum)) {
          fail(oascpp::schema::SchemaError::schema_invalid, "exclusiveMinimum: true requires minimum");
          return;
        }
        node.exclusive_minimum = node.minimum;
        node.present |= keyword_bit(Keyword::exclusive_minimum);
        node.present &= ~keyword_bit(Keyword::minimum);
      }
    } else {
      if (active_profile().exclusive_is_boolean) {
        fail(oascpp::schema::SchemaError::schema_invalid, "exclusiveMinimum must be a boolean in this dialect");
        return;
      }
      NumberView value;
      if (!read_number(exclusive_minimum, "exclusiveMinimum", value)) {
        return;
      }
      node.exclusive_minimum = value;
      node.present |= keyword_bit(Keyword::exclusive_minimum);
    }
  }

  const ValueView maximum = view.find("maximum");
  if (maximum.valid()) {
    NumberView value;
    if (!read_number(maximum, "maximum", value)) {
      return;
    }
    node.maximum = value;
    node.present |= keyword_bit(Keyword::maximum);
  }

  const ValueView exclusive_maximum = view.find("exclusiveMaximum");
  if (exclusive_maximum.valid()) {
    if (exclusive_maximum.is_boolean()) {
      if (!active_profile().exclusive_is_boolean) {
        fail(oascpp::schema::SchemaError::schema_invalid, "exclusiveMaximum must be a number in this dialect");
        return;
      }
      if (exclusive_maximum.as_boolean()) {
        if (!has_keyword(node.present, Keyword::maximum)) {
          fail(oascpp::schema::SchemaError::schema_invalid, "exclusiveMaximum: true requires maximum");
          return;
        }
        node.exclusive_maximum = node.maximum;
        node.present |= keyword_bit(Keyword::exclusive_maximum);
        node.present &= ~keyword_bit(Keyword::maximum);
      }
    } else {
      if (active_profile().exclusive_is_boolean) {
        fail(oascpp::schema::SchemaError::schema_invalid, "exclusiveMaximum must be a boolean in this dialect");
        return;
      }
      NumberView value;
      if (!read_number(exclusive_maximum, "exclusiveMaximum", value)) {
        return;
      }
      node.exclusive_maximum = value;
      node.present |= keyword_bit(Keyword::exclusive_maximum);
    }
  }
}

}  // namespace oascpp::schema
