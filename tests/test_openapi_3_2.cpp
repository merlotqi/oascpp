#include <gtest/gtest.h>

#include <memory>
#include <oascpp/openapi/openapi.hpp>
#include <string>

#include "json_dsl.hpp"

namespace {

namespace oa = oascpp::openapi;
namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppOpenApi32, compiles_valid_3_2_0_and_3_2_1_documents) {
  for (const char* version : {"3.2.0", "3.2.1"}) {
    auto raw = make_document(Json::object({
        {"openapi", version},
        {"info", Json::object({{"title", "Test API"}, {"version", "1.0.0"}})},
        {"components",
         Json::object({
             {"schemas",
              Json::object({
                  {"Pet",
                   Json::object({
                       {"type", "object"},
                       {"properties", Json::object({{"name", Json::object({{"type", "string"}})}})},
                       {"required", Json::array({"name"})},
                   })},
              })},
             {"mediaTypes", Json::object({})},
         })},
    }));

    const auto compiled = oa::Document::compile(std::move(raw));
    ASSERT_TRUE(compiled.has_value()) << version << ": " << compiled.error().message;
    const oa::Document& doc = compiled.value();
    EXPECT_EQ(doc.spec_version(), oa::SpecVersion::openapi_3_2);
    EXPECT_EQ(doc.openapi_version(), version);

    const auto ok_pet = make_document(Json::object({{"name", "Milo"}}));
    EXPECT_TRUE(doc.validate_schema("Pet", ok_pet.root()).ok());
    const auto bad_pet = make_document(Json::object({{"name", 42}}));
    EXPECT_FALSE(doc.validate_schema("Pet", bad_pet.root()).ok());
  }
}

TEST(OascppOpenApi32, self_resolves_relative_external_schema_and_openapi_refs) {
  auto external_schemas = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$defs",
       Json::object({
           {"Pet",
            Json::object({
                {"type", "object"},
                {"properties", Json::object({{"name", Json::object({{"type", "string"}, {"minLength", 1}})}})},
                {"required", Json::array({"name"})},
            })},
       })},
  })));

  auto external_responses = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"components",
       Json::object({
           {"responses",
            Json::object({
                {"PetResponse",
                 Json::object({
                     {"description", "A pet"},
                     {"content",
                      Json::object({
                          {"application/json",
                           Json::object({
                               {"schema", Json::object({{"$ref", "../schemas/pet.json#/$defs/Pet"}})},
                           })},
                      })},
                 })},
            })},
       })},
  })));

  js::SchemaRegistry registry;
  ASSERT_TRUE(registry.add("https://example.com/api/v1/schemas/pet.json", external_schemas).has_value());
  ASSERT_TRUE(registry.add("https://example.com/api/v1/responses/pet.json", external_responses).has_value());

  auto root = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"$self", "https://example.com/api/v1/openapi.json"},
      {"info", Json::object({{"title", "Self Ref API"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"PetAlias", Json::object({{"$ref", "schemas/pet.json#/$defs/Pet"}})},
            })},
       })},
      {"paths",
       Json::object({
           {"/pets",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "getPet"},
                     {"responses",
                      Json::object({
                          {"200", Json::object({{"$ref", "responses/pet.json#/components/responses/PetResponse"}})},
                      })},
                 })},
            })},
       })},
  }));

  // Deliberately omit CompileOptions::base_uri; $self supplies the base URI.
  oa::CompileOptions options;
  options.registry = &registry;
  const auto compiled = oa::Document::compile(std::move(root), options);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  const auto good = make_document(Json::object({{"name", "Luna"}}));
  const auto bad = make_document(Json::object({{"name", ""}}));
  EXPECT_TRUE(doc.validate_schema("PetAlias", good.root()).ok());
  EXPECT_FALSE(doc.validate_schema("PetAlias", bad.root()).ok());
  EXPECT_TRUE(doc.validate_response_body("getPet", 200, "application/json", good.root()).ok());
  EXPECT_FALSE(doc.validate_response_body("getPet", 200, "application/json", bad.root()).ok());
}

TEST(OascppOpenApi32, relative_self_resolves_against_compile_options_base_uri) {
  auto external = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$defs",
       Json::object({
           {"Item",
            Json::object({
                {"type", "object"},
                {"properties", Json::object({{"id", Json::object({{"type", "integer"}})}})},
                {"required", Json::array({"id"})},
            })},
       })},
  })));

  js::SchemaRegistry registry;
  ASSERT_TRUE(registry.add("https://example.com/v2/schemas/item.json", external).has_value());

  auto root = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"$self", "v2/openapi.json"},
      {"info", Json::object({{"title", "Relative Self API"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"Item", Json::object({{"$ref", "schemas/item.json#/$defs/Item"}})},
            })},
       })},
  }));

  oa::CompileOptions options;
  options.registry = &registry;
  options.base_uri = "https://example.com/root.json";

  const auto compiled = oa::Document::compile(std::move(root), options);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  const auto good = make_document(Json::object({{"id", 7}}));
  const auto bad = make_document(Json::object({{"id", "nope"}}));
  EXPECT_TRUE(compiled.value().validate_schema("Item", good.root()).ok());
  EXPECT_FALSE(compiled.value().validate_schema("Item", bad.root()).ok());
}

TEST(OascppOpenApi32, rejects_self_in_3_0_and_3_1) {
  for (const char* version : {"3.0.3", "3.1.0"}) {
    auto doc = make_document(Json::object({
        {"openapi", version},
        {"$self", "https://example.com/openapi.json"},
        {"info", Json::object({{"title", "Old"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value()) << version;
    EXPECT_EQ(res.error().code, ErrorCode::unexpected_field) << version;
  }
}

TEST(OascppOpenApi32, rejects_invalid_self_values_in_3_2) {
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.2.0"},
        {"$self", 123},
        {"info", Json::object({{"title", "BadSelf"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_type);
  }
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.2.0"},
        {"$self", ""},
        {"info", Json::object({{"title", "EmptySelf"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
  }
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.2.0"},
        {"$self", "https://example.com/api.json#frag"},
        {"info", Json::object({{"title", "FragSelf"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
  }
}

TEST(OascppOpenApi32, rejects_malformed_3_2_versions) {
  for (const char* bad_ver : {"3.2.", "3.2.abc"}) {
    auto doc = make_document(Json::object({
        {"openapi", bad_ver},
        {"info", Json::object({{"title", "BadVer"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value()) << bad_ver;
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value) << bad_ver;
  }
}

TEST(OascppOpenApi32, rejects_component_media_types_in_3_0_and_3_1) {
  for (const char* version : {"3.0.3", "3.1.0"}) {
    auto doc = make_document(Json::object({
        {"openapi", version},
        {"info", Json::object({{"title", "Old"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
        {"components", Json::object({{"mediaTypes", Json::object({})}})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value()) << version;
    EXPECT_EQ(res.error().code, ErrorCode::unexpected_field) << version;
  }
}

}  // namespace
