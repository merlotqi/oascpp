#include <gtest/gtest.h>

#include <oascpp/schema/inspect.hpp>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaInspect, basic_types_and_boolean_schemas) {
  const auto int_s = js::Schema::compile(make_document(Json::object({{"type", "integer"}}))).value();
  const js::TypeHint int_h = js::type_hint(int_s.compiled(), int_s.compiled().root());
  EXPECT_EQ(int_h.possible_types, js::type_bit_integer);
  EXPECT_FALSE(int_h.nullable);
  EXPECT_FALSE(int_h.never);

  const auto nullable_s =
      js::Schema::compile(make_document(Json::object({{"type", Json::array({"integer", "null"})}}))).value();
  const js::TypeHint null_h = js::type_hint(nullable_s.compiled(), nullable_s.compiled().root());
  EXPECT_EQ(null_h.possible_types, static_cast<std::uint8_t>(js::type_bit_integer | js::type_bit_null));
  EXPECT_TRUE(null_h.nullable);

  const auto false_s = js::Schema::compile(make_document(Json(false))).value();
  EXPECT_TRUE(js::type_hint(false_s.compiled(), false_s.compiled().root()).never);

  const auto true_s = js::Schema::compile(make_document(Json(true))).value();
  const js::TypeHint true_h = js::type_hint(true_s.compiled(), true_s.compiled().root());
  EXPECT_EQ(true_h.possible_types, 0u);
  EXPECT_FALSE(true_h.never);
}

TEST(OascppSchemaInspect, composition_ref_enum_const_and_cycles) {
  const auto allof = js::Schema::compile(make_document(Json::object({
                                             {"allOf", Json::array({
                                                           Json::object({{"type", Json::array({"number", "string"})}}),
                                                           Json::object({{"type", "integer"}}),
                                                       })},
                                         })))
                         .value();
  EXPECT_EQ(js::type_hint(allof.compiled(), allof.compiled().root()).possible_types, js::type_bit_integer);

  const auto anyof = js::Schema::compile(make_document(Json::object({
                                             {"anyOf", Json::array({
                                                           Json::object({{"type", "integer"}}),
                                                           Json::object({{"type", "string"}}),
                                                       })},
                                         })))
                         .value();
  EXPECT_EQ(js::type_hint(anyof.compiled(), anyof.compiled().root()).possible_types,
            static_cast<std::uint8_t>(js::type_bit_integer | js::type_bit_string));

  const auto enum_s = js::Schema::compile(make_document(Json::object({
                                              {"enum", Json::array({1, "a", nullptr})},
                                          })))
                          .value();
  const js::TypeHint enum_h = js::type_hint(enum_s.compiled(), enum_s.compiled().root());
  EXPECT_EQ(enum_h.possible_types,
            static_cast<std::uint8_t>(js::type_bit_integer | js::type_bit_string | js::type_bit_null));
  EXPECT_TRUE(enum_h.nullable);

  const auto cycle_s =
      js::Schema::compile(make_document(Json::object({
                              {"$defs", Json::object({{"loop", Json::object({{"$ref", "#/$defs/loop"}})}})},
                              {"$ref", "#/$defs/loop"},
                          })))
          .value();
  const js::TypeHint cycle_h = js::type_hint(cycle_s.compiled(), cycle_s.compiled().root());
  EXPECT_EQ(cycle_h.possible_types, 0u);
  EXPECT_FALSE(cycle_h.never);
}

TEST(OascppSchemaInspect, collects_property_and_item_schemas) {
  const auto obj_s =
      js::Schema::compile(make_document(Json::object({
                              {"type", "object"},
                              {"properties", Json::object({{"id", Json::object({{"type", "integer"}})}})},
                              {"additionalProperties", Json::object({{"type", "string"}})},
                          })))
          .value();
  const auto id_schemas = js::property_schemas(obj_s.compiled(), obj_s.compiled().root(), "id");
  ASSERT_EQ(id_schemas.size(), 1u);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), id_schemas[0]).possible_types, js::type_bit_integer);

  const auto other_schemas = js::property_schemas(obj_s.compiled(), obj_s.compiled().root(), "other");
  ASSERT_EQ(other_schemas.size(), 1u);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), other_schemas[0]).possible_types, js::type_bit_string);

  const auto arr_s = js::Schema::compile(make_document(Json::object({
                                             {"prefixItems", Json::array({Json::object({{"type", "boolean"}})})},
                                             {"items", Json::object({{"type", "number"}})},
                                         })))
                         .value();
  const auto item0 = js::item_schemas(arr_s.compiled(), arr_s.compiled().root(), 0);
  ASSERT_EQ(item0.size(), 1u);
  EXPECT_EQ(js::type_hint(arr_s.compiled(), item0[0]).possible_types, js::type_bit_boolean);

  const auto item1 = js::item_schemas(arr_s.compiled(), arr_s.compiled().root(), 1);
  ASSERT_EQ(item1.size(), 1u);
  EXPECT_EQ(js::type_hint(arr_s.compiled(), item1[0]).possible_types, js::type_bit_number);
}

TEST(OascppSchemaInspect, keeps_additional_properties_alongside_pattern_properties) {
  const auto obj_s =
      js::Schema::compile(make_document(Json::object({
                              {"type", "object"},
                              {"properties", Json::object({{"known", Json::object({{"type", "boolean"}})}})},
                              {"patternProperties", Json::object({{"^x-", Json::object({{"type", "integer"}})}})},
                              {"additionalProperties", Json::object({{"type", "string"}})},
                          })))
          .value();

  // Unknown member may match ^x- OR fall through to additionalProperties.
  const auto unknown = js::property_schemas(obj_s.compiled(), obj_s.compiled().root(), "other");
  ASSERT_EQ(unknown.size(), 2u);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), unknown[0]).possible_types, js::type_bit_integer);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), unknown[1]).possible_types, js::type_bit_string);

  // Known member is covered by `properties`, so additionalProperties cannot apply.
  const auto known = js::property_schemas(obj_s.compiled(), obj_s.compiled().root(), "known");
  ASSERT_EQ(known.size(), 2u);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), known[0]).possible_types, js::type_bit_boolean);
  EXPECT_EQ(js::type_hint(obj_s.compiled(), known[1]).possible_types, js::type_bit_integer);
}

}  // namespace
