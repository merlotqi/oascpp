/**
 * @file dialect.hpp
 * @brief Data-driven dialect and vocabulary profiles for the JSON Schema interpreter.
 *
 * One interpreter serves every dialect; what differs is data: which keywords
 * exist, whether $ref siblings apply, how exclusive bounds are spelled, and
 * whether nullable is a keyword. Keeping this as a table rather than a second
 * compiler is deliberate.
 */

#pragma once

#include <cstdint>
#include <oascpp/value.hpp>
#include <string_view>

namespace oascpp::schema {

/** @brief Schema language variants understood by the compiler. */
enum class Dialect : std::uint8_t {
  draft2020_12 = 0,
  draft2019_09,
  draft7,
  draft4,
  openapi30,
  openapi31,
  // Inspect the root `$schema` instead of trusting the caller. Resolved by the
  // compiler before any keyword is read; never a profile of its own.
  auto_detect,
};

/**
 * @brief One bit per standard 2020-12 vocabulary.
 * @note A meta-schema's $vocabulary object decides which families are active.
 */
enum VocabularyBit : std::uint16_t {
  vocab_none = 0,
  vocab_core = 1u << 0,
  vocab_applicator = 1u << 1,
  vocab_unevaluated = 1u << 2,
  vocab_validation = 1u << 3,
  vocab_meta_data = 1u << 4,
  vocab_format_annotation = 1u << 5,
  vocab_format_assertion = 1u << 6,
  vocab_content = 1u << 7,
};

/** @brief Standard vocabulary mask; format-assertion is excluded by default. */
inline constexpr std::uint16_t vocab_standard = vocab_core | vocab_applicator | vocab_unevaluated | vocab_validation |
                                                vocab_meta_data | vocab_format_annotation | vocab_content;

/**
 * @brief Maps a standard vocabulary URI to its bit.
 * @param uri Vocabulary URI from a meta-schema's $vocabulary object.
 * @return The corresponding VocabularyBit, or vocab_none when unrecognised.
 */
[[nodiscard]] inline std::uint16_t vocabulary_bit(std::string_view uri) noexcept {
  if (uri == "https://json-schema.org/draft/2020-12/vocab/core") {
    return vocab_core;
  }
  if (uri == "https://json-schema.org/draft/2020-12/vocab/applicator") {
    return vocab_applicator;
  }
  if (uri == "https://json-schema.org/draft/2020-12/vocab/unevaluated") {
    return vocab_unevaluated;
  }
  if (uri == "https://json-schema.org/draft/2020-12/vocab/validation") {
    return vocab_validation;
  }
  if (uri == "https://json-schema.org/draft/2020-12/vocab/meta-data") {
    return vocab_meta_data;
  }
  if (uri == "https://json-schema.org/draft/2020-12/vocab/format-annotation") {
    return vocab_format_annotation;
  }
  if (uri == "https://json-schema.org/draft/2020-12/vocab/format-assertion") {
    return vocab_format_assertion;
  }
  if (uri == "https://json-schema.org/draft/2020-12/vocab/content") {
    return vocab_content;
  }
  return vocab_none;
}

/**
 * @brief Default vocabulary mask for a dialect when no meta-schema narrows it.
 * @param dialect Concrete dialect; auto_detect yields no vocabularies.
 * @return Bit mask of active standard vocabularies.
 */
[[nodiscard]] inline std::uint16_t default_vocabularies(Dialect dialect) noexcept {
  switch (dialect) {
    case Dialect::draft2020_12:
    case Dialect::openapi31:
      return vocab_standard;
    case Dialect::openapi30:
      return vocab_core | vocab_applicator | vocab_validation | vocab_meta_data | vocab_format_annotation;
    default:
      return 0;
  }
}

/**
 * @brief Runtime behaviour switches selected per compiled schema resource.
 * @note Every flag is branched on by the shared interpreter, not by a separate compiler.
 */
struct DialectProfile {
  Dialect dialect = Dialect::draft2020_12;
  bool supported = false;

  // OpenAPI 3.0 lets a schema admit null through `nullable: true` instead of a
  // type union.
  bool allows_nullable = false;
  bool allows_null_type = true;

  // In draft 4 through 7 and OpenAPI 3.0 a $ref replaces its siblings; in 3.1
  // and 2019-09+ the other keywords keep applying.
  bool ref_siblings_apply = false;

  // draft4 spells exclusive bounds as `exclusiveMinimum: true` next to
  // `minimum`, while draft6+ uses a numeric `exclusiveMinimum`.
  bool exclusive_is_boolean = false;

  // unevaluatedProperties / unevaluatedItems exist from 2019-09 on.
  bool has_unevaluated = false;

  // $dynamicRef and $dynamicAnchor exist from 2020-12 on.
  bool has_dynamic_ref = false;

  // 2020-12 renamed `definitions` to `$defs`.
  std::string_view defs_keyword = "$defs";
  std::string_view legacy_definitions_keyword = "definitions";

  // draft4 allowed `type` to hold only one name, but that restriction is not
  // worth a separate code path; the array form is accepted everywhere.
  bool type_may_be_array = true;

  // In 3.0 the `items` keyword must be an object, and tuple validation moved to
  // `additionalItems`; from 2020-12 `items` is a single schema and tuples use
  // `prefixItems`.
  bool has_prefix_items = true;
  bool has_if_then_else = true;
  bool has_contains = true;
  bool has_const = true;
  bool has_dependent_keywords = true;
};

/**
 * @brief Returns the behaviour profile for a concrete dialect.
 * @param dialect Dialect to describe; auto_detect has no profile of its own.
 * @return Profile with supported set only for implemented dialects.
 */
[[nodiscard]] constexpr DialectProfile profile_for(Dialect dialect) noexcept {
  DialectProfile profile;
  profile.dialect = dialect;
  switch (dialect) {
    case Dialect::draft2020_12:
      profile.supported = true;
      profile.ref_siblings_apply = true;
      profile.has_unevaluated = true;
      profile.has_dynamic_ref = true;
      profile.defs_keyword = "$defs";
      break;
    case Dialect::draft2019_09:
      profile.ref_siblings_apply = true;
      profile.has_unevaluated = true;
      profile.defs_keyword = "$defs";
      break;
    case Dialect::draft7:
      profile.defs_keyword = "definitions";
      profile.has_dynamic_ref = false;
      break;
    case Dialect::draft4:
      profile.exclusive_is_boolean = true;
      profile.has_prefix_items = false;
      profile.has_if_then_else = false;
      profile.has_contains = false;
      profile.has_const = false;
      profile.has_dependent_keywords = false;
      profile.defs_keyword = "definitions";
      break;
    case Dialect::openapi30:
      profile.supported = true;
      profile.allows_nullable = true;
      profile.allows_null_type = false;
      profile.ref_siblings_apply = false;
      profile.exclusive_is_boolean = true;
      profile.type_may_be_array = false;
      profile.has_prefix_items = false;
      profile.has_if_then_else = false;
      profile.has_contains = false;
      profile.has_const = false;
      profile.has_dependent_keywords = false;
      profile.has_unevaluated = false;
      profile.has_dynamic_ref = false;
      profile.defs_keyword = "definitions";
      break;
    case Dialect::openapi31:
      profile.supported = true;
      profile.ref_siblings_apply = true;
      profile.has_unevaluated = true;
      profile.has_dynamic_ref = true;
      profile.defs_keyword = "$defs";
      break;
    case Dialect::auto_detect:
      // Resolved to a concrete dialect before profile_for() is consulted.
      break;
  }
  return profile;
}

}  // namespace oascpp::schema
