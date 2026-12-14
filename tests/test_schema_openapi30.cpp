#include <gtest/gtest.h>

#include <oascpp/schema/schema.hpp>
#include <vector>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp_test::Json;
using oascpp_test::make_document;

[[nodiscard]] oascpp::Result<js::Schema> compile_oas30(const Json& schema_json) {
  js::CompileOptions opts;
  opts.dialect = js::Dialect::openapi30;
  return js::Schema::compile(make_document(schema_json), opts);
}

TEST(OascppSchemaOpenApi30, supports_nullable_true_false_and_rejects_non_boolean) {
  const auto nullable_true = compile_oas30(Json::object({
      {"type", "string"},
      {"nullable", true},
  }));
  ASSERT_TRUE(nullable_true.has_value()) << nullable_true.error().message;
  EXPECT_TRUE(nullable_true.value().validate(make_document(Json("hello")).root()).ok());
  EXPECT_TRUE(nullable_true.value().validate(make_document(Json(nullptr)).root()).ok());
  EXPECT_EQ(nullable_true.value().validate(make_document(Json(42)).root()).first_error_code(),
            oascpp::schema::SchemaError::type_mismatch);

  const auto nullable_false = compile_oas30(Json::object({
      {"type", "string"},
      {"nullable", false},
  }));
  ASSERT_TRUE(nullable_false.has_value()) << nullable_false.error().message;
  EXPECT_TRUE(nullable_false.value().validate(make_document(Json("hello")).root()).ok());
  EXPECT_EQ(nullable_false.value().validate(make_document(Json(nullptr)).root()).first_error_code(),
            oascpp::schema::SchemaError::type_mismatch);

  const auto nullable_invalid = compile_oas30(Json::object({
      {"type", "string"},
      {"nullable", "yes"},
  }));
  ASSERT_FALSE(nullable_invalid.has_value());
  EXPECT_EQ(nullable_invalid.error().code, oascpp::schema::SchemaError::schema_invalid);
}

TEST(OascppSchemaOpenApi30, supports_boolean_exclusive_bounds_and_rejects_numeric_or_missing_bound) {
  const auto exclusive_true = compile_oas30(Json::object({
      {"type", "number"},
      {"minimum", 0},
      {"exclusiveMinimum", true},
      {"maximum", 10},
      {"exclusiveMaximum", true},
  }));
  ASSERT_TRUE(exclusive_true.has_value()) << exclusive_true.error().message;
  EXPECT_TRUE(exclusive_true.value().validate(make_document(Json(5)).root()).ok());
  EXPECT_EQ(exclusive_true.value().validate(make_document(Json(0)).root()).first_error_code(),
            oascpp::schema::SchemaError::numeric_exclusive_minimum);
  EXPECT_EQ(exclusive_true.value().validate(make_document(Json(10)).root()).first_error_code(),
            oascpp::schema::SchemaError::numeric_exclusive_maximum);

  const auto exclusive_false = compile_oas30(Json::object({
      {"type", "number"},
      {"minimum", 0},
      {"exclusiveMinimum", false},
      {"maximum", 10},
      {"exclusiveMaximum", false},
  }));
  ASSERT_TRUE(exclusive_false.has_value()) << exclusive_false.error().message;
  EXPECT_TRUE(exclusive_false.value().validate(make_document(Json(0)).root()).ok());
  EXPECT_TRUE(exclusive_false.value().validate(make_document(Json(10)).root()).ok());

  const auto missing_min = compile_oas30(Json::object({
      {"type", "number"},
      {"exclusiveMinimum", true},
  }));
  ASSERT_FALSE(missing_min.has_value());
  EXPECT_EQ(missing_min.error().code, oascpp::schema::SchemaError::schema_invalid);

  const auto missing_max = compile_oas30(Json::object({
      {"type", "number"},
      {"exclusiveMaximum", true},
  }));
  ASSERT_FALSE(missing_max.has_value());
  EXPECT_EQ(missing_max.error().code, oascpp::schema::SchemaError::schema_invalid);

  const auto numeric_min = compile_oas30(Json::object({
      {"type", "number"},
      {"exclusiveMinimum", 5},
  }));
  ASSERT_FALSE(numeric_min.has_value());
  EXPECT_EQ(numeric_min.error().code, oascpp::schema::SchemaError::schema_invalid);

  const auto numeric_max = compile_oas30(Json::object({
      {"type", "number"},
      {"exclusiveMaximum", 10},
  }));
  ASSERT_FALSE(numeric_max.has_value());
  EXPECT_EQ(numeric_max.error().code, oascpp::schema::SchemaError::schema_invalid);
}

TEST(OascppSchemaOpenApi30, ref_suppresses_sibling_keywords) {
  const auto compiled = compile_oas30(Json::object({
      {"definitions", Json::object({
                          {"Name", Json::object({{"type", "string"}})},
                      })},
      {"$ref", "#/definitions/Name"},
      {"nullable", true},
      {"maxLength", 3},
  }));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  // Sibling `maxLength: 3` is ignored.
  EXPECT_TRUE(compiled.value().validate(make_document(Json("abcdef")).root()).ok());

  // Sibling `nullable: true` is ignored, so null is rejected by Name's `type: "string"`.
  EXPECT_EQ(compiled.value().validate(make_document(Json(nullptr)).root()).first_error_code(),
            oascpp::schema::SchemaError::type_mismatch);
}

TEST(OascppSchemaOpenApi30, rejects_unsupported_2020_12_keywords) {
  struct Case {
    const char* name;
    Json schema;
  };
  const std::vector<Case> cases = {
      {"type_array", Json::object({{"type", Json::array({"string", "null"})}})},
      {"type_null", Json::object({{"type", "null"}})},
      {"const", Json::object({{"const", "fixed"}})},
      {"prefixItems", Json::object({{"prefixItems", Json::array({Json::object({{"type", "string"}})})}})},
      {"contains", Json::object({{"contains", Json::object({{"type", "number"}})}})},
      {"minContains", Json::object({{"minContains", 1}})},
      {"maxContains", Json::object({{"maxContains", 2}})},
      {"if", Json::object({{"if", Json::object({{"type", "string"}})}})},
      {"then", Json::object({{"then", Json::object({{"type", "string"}})}})},
      {"else", Json::object({{"else", Json::object({{"type", "string"}})}})},
      {"dependentRequired", Json::object({{"dependentRequired", Json::object({{"a", Json::array({"b"})}})}})},
      {"dependentSchemas",
       Json::object({{"dependentSchemas", Json::object({{"a", Json::object({{"type", "object"}})}})}})},
      {"unevaluatedProperties", Json::object({{"unevaluatedProperties", false}})},
      {"unevaluatedItems", Json::object({{"unevaluatedItems", false}})},
      {"$dynamicRef", Json::object({{"$dynamicRef", "#meta"}})},
  };

  for (const Case& c : cases) {
    const auto compiled = compile_oas30(c.schema);
    EXPECT_FALSE(compiled.has_value()) << "Expected rejection for " << c.name;
    if (!compiled.has_value()) {
      EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::schema_invalid)
          << "Wrong error code for " << c.name;
    }
  }
}

TEST(OascppSchemaOpenApi30, captures_ecma_262_oas_extension_keywords) {
  const auto compiled = compile_oas30(Json::object({
      {"type", "object"},
      {"discriminator", Json::object({{"propertyName", "petType"}})},
      {"xml", Json::object({{"name", "pet"}})},
      {"externalDocs", Json::object({{"url", "https://example.com/docs"}})},
      {"example", Json::object({{"petType", "dog"}})},
  }));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  const js::CompiledSchema& graph = compiled.value().compiled();
  const oascpp::ValueView disc = graph.keyword_value(graph.root(), "discriminator");
  ASSERT_TRUE(disc.is_object());
  EXPECT_EQ(disc.find("propertyName").as_string(), "petType");
  EXPECT_TRUE(graph.keyword_value(graph.root(), "xml").is_object());
  EXPECT_TRUE(graph.keyword_value(graph.root(), "externalDocs").is_object());
  EXPECT_TRUE(graph.keyword_value(graph.root(), "example").is_object());
  EXPECT_FALSE(graph.keyword_value(graph.root(), "nonexistent").valid());
}

TEST(OascppSchemaOpenApi30, required_relaxes_read_only_on_request_and_write_only_on_response) {
  const Json schema_json = Json::object({
      {"definitions", Json::object({
                          {"ReadOnlyId", Json::object({
                                             {"type", "string"},
                                             {"readOnly", true},
                                         })},
                      })},
      {"type", "object"},
      {"properties", Json::object({
                         {"id", Json::object({{"$ref", "#/definitions/ReadOnlyId"}})},
                         {"name", Json::object({{"type", "string"}})},
                         {"secret", Json::object({
                                        {"type", "string"},
                                        {"writeOnly", true},
                                    })},
                     })},
      {"required", Json::array({"id", "name", "secret"})},
  });

  for (const js::Dialect dialect : {js::Dialect::openapi30, js::Dialect::openapi31}) {
    js::CompileOptions compile_opts;
    compile_opts.dialect = dialect;
    const auto compiled = js::Schema::compile(make_document(schema_json), compile_opts);
    ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
    const js::Schema& schema = compiled.value();

    // Request mode: readOnly `id` is relaxed from `required`, `name` stays required, sending `id` fails.
    js::ValidationOptions req_opts;
    req_opts.access_mode = js::AccessMode::request;
    EXPECT_TRUE(
        schema.validate(make_document(Json::object({{"name", "alice"}, {"secret", "s3cr3t"}})).root(), req_opts).ok());
    EXPECT_EQ(schema.validate(make_document(Json::object({{"secret", "s3cr3t"}})).root(), req_opts).first_error_code(),
              oascpp::schema::SchemaError::object_required);
    EXPECT_EQ(schema
                  .validate(make_document(Json::object({{"id", "1"}, {"name", "alice"}, {"secret", "s3cr3t"}})).root(),
                            req_opts)
                  .first_error_code(),
              oascpp::schema::SchemaError::object_read_only_property);

    // Response mode: writeOnly `secret` is relaxed from `required`, `name` stays required, sending `secret` fails.
    js::ValidationOptions resp_opts;
    resp_opts.access_mode = js::AccessMode::response;
    EXPECT_TRUE(schema.validate(make_document(Json::object({{"id", "1"}, {"name", "alice"}})).root(), resp_opts).ok());
    EXPECT_EQ(schema.validate(make_document(Json::object({{"id", "1"}})).root(), resp_opts).first_error_code(),
              oascpp::schema::SchemaError::object_required);
    EXPECT_EQ(schema
                  .validate(make_document(Json::object({{"id", "1"}, {"name", "alice"}, {"secret", "s3cr3t"}})).root(),
                            resp_opts)
                  .first_error_code(),
              oascpp::schema::SchemaError::object_write_only_property);

    // None mode: no relaxation, omitting `id` fails `object_required`.
    js::ValidationOptions none_opts;
    none_opts.access_mode = js::AccessMode::none;
    EXPECT_EQ(schema.validate(make_document(Json::object({{"name", "alice"}, {"secret", "s3cr3t"}})).root(), none_opts)
                  .first_error_code(),
              oascpp::schema::SchemaError::object_required);
  }
}

}  // namespace
