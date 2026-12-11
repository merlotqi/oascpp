#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <oascpp/openapi/openapi.hpp>
#include <optional>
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

TEST(OascppOpenApi32, supports_query_method_in_3_2_and_ignores_in_3_1) {
  auto doc32 = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"info", Json::object({{"title", "Query API"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/search",
            Json::object({
                {"query",
                 Json::object({
                     {"operationId", "searchItems"},
                     {"requestBody",
                      Json::object({
                          {"required", true},
                          {"content",
                           Json::object({
                               {"application/json",
                                Json::object({
                                    {"schema",
                                     Json::object({
                                         {"type", "object"},
                                         {"properties", Json::object({{"q", Json::object({{"type", "string"}})}})},
                                         {"required", Json::array({"q"})},
                                     })},
                                })},
                           })},
                      })},
                     {"responses", Json::object({{"200", Json::object({{"description", "OK"}})}})},
                 })},
            })},
       })},
  }));

  const auto compiled32 = oa::Document::compile(std::move(doc32));
  ASSERT_TRUE(compiled32.has_value()) << compiled32.error().message;
  const oa::Document& doc = compiled32.value();

  const oa::Operation* op = doc.find_operation("QUERY", "/search");
  ASSERT_NE(op, nullptr);
  EXPECT_EQ(op->operation_id, "searchItems");

  const auto good = make_document(Json::object({{"q", "widgets"}}));
  const auto bad = make_document(Json::object({{"q", 123}}));
  EXPECT_TRUE(doc.validate_request_body("QUERY", "/search", "application/json", good.root()).ok());
  EXPECT_FALSE(doc.validate_request_body("QUERY", "/search", "application/json", bad.root()).ok());

  auto doc31 = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Old Query API"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/search",
            Json::object({
                {"query", Json::object({{"operationId", "ignoredIn31"}})},
            })},
       })},
  }));
  const auto compiled31 = oa::Document::compile(std::move(doc31));
  ASSERT_TRUE(compiled31.has_value()) << compiled31.error().message;
  EXPECT_EQ(compiled31.value().find_operation("QUERY", "/search"), nullptr);
}

TEST(OascppOpenApi32, supports_additional_operations_and_validates_constraints) {
  auto doc32 = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"info", Json::object({{"title", "WebDAV API"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/files",
            Json::object({
                {"additionalOperations",
                 Json::object({
                     {"PROPFIND",
                      Json::object({
                          {"operationId", "propfindFiles"},
                          {"responses", Json::object({{"207", Json::object({{"description", "Multi-Status"}})}})},
                      })},
                 })},
            })},
       })},
  }));

  const auto compiled = oa::Document::compile(std::move(doc32));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Operation* op = compiled.value().find_operation("PROPFIND", "/files");
  ASSERT_NE(op, nullptr);
  EXPECT_EQ(op->operation_id, "propfindFiles");

  // Reject collision with standard HTTP method (case-insensitive).
  for (const char* standard_method : {"POST", "query"}) {
    auto collide = make_document(Json::object({
        {"openapi", "3.2.0"},
        {"info", Json::object({{"title", "Collide"}, {"version", "1.0.0"}})},
        {"paths",
         Json::object({
             {"/files",
              Json::object({
                  {"additionalOperations",
                   Json::object({
                       {standard_method, Json::object({{"operationId", "bad"}})},
                   })},
              })},
         })},
    }));
    const auto res = oa::Document::compile(std::move(collide));
    ASSERT_FALSE(res.has_value()) << standard_method;
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value) << standard_method;
  }

  // Reject case-insensitive duplicate within additionalOperations.
  {
    auto dup = make_document(Json::object({
        {"openapi", "3.2.0"},
        {"info", Json::object({{"title", "Dup"}, {"version", "1.0.0"}})},
        {"paths",
         Json::object({
             {"/files",
              Json::object({
                  {"additionalOperations",
                   Json::object({
                       {"PROPFIND", Json::object({{"operationId", "op1"}})},
                       {"propfind", Json::object({{"operationId", "op2"}})},
                   })},
              })},
         })},
    }));
    const auto res = oa::Document::compile(std::move(dup));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
  }

  // Reject additionalOperations in OpenAPI 3.1.0.
  {
    auto doc31 = make_document(Json::object({
        {"openapi", "3.1.0"},
        {"info", Json::object({{"title", "Old"}, {"version", "1.0.0"}})},
        {"paths",
         Json::object({
             {"/files",
              Json::object({
                  {"additionalOperations",
                   Json::object({
                       {"PROPFIND", Json::object({{"operationId", "op1"}})},
                   })},
              })},
         })},
    }));
    const auto res = oa::Document::compile(std::move(doc31));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::unexpected_field);
  }
}

TEST(OascppOpenApi32, supports_media_type_ref_in_3_2_and_rejects_in_3_1) {
  auto doc32 = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"info", Json::object({{"title", "MediaType Ref API"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"mediaTypes",
            Json::object({
                {"JsonPet",
                 Json::object({
                     {"schema",
                      Json::object({
                          {"type", "object"},
                          {"properties", Json::object({{"name", Json::object({{"type", "string"}})}})},
                          {"required", Json::array({"name"})},
                      })},
                 })},
            })},
       })},
      {"paths",
       Json::object({
           {"/pets",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "createPet"},
                     {"requestBody",
                      Json::object({
                          {"content",
                           Json::object({
                               {"application/json", Json::object({{"$ref", "#/components/mediaTypes/JsonPet"}})},
                           })},
                      })},
                     {"responses", Json::object({{"201", Json::object({{"description", "Created"}})}})},
                 })},
            })},
       })},
  }));

  const auto compiled = oa::Document::compile(std::move(doc32));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  const auto good = make_document(Json::object({{"name", "Biscuit"}}));
  const auto bad = make_document(Json::object({{"name", 99}}));
  EXPECT_TRUE(doc.validate_request_body("createPet", "application/json", good.root()).ok());
  EXPECT_FALSE(doc.validate_request_body("createPet", "application/json", bad.root()).ok());

  // Reject MediaType $ref in OpenAPI 3.1.0.
  auto doc31 = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Old"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/pets",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "createPet"},
                     {"requestBody",
                      Json::object({
                          {"content",
                           Json::object({
                               {"application/json", Json::object({{"$ref", "#/components/mediaTypes/JsonPet"}})},
                           })},
                      })},
                     {"responses", Json::object({{"201", Json::object({{"description", "Created"}})}})},
                 })},
            })},
       })},
  }));
  const auto res31 = oa::Document::compile(std::move(doc31));
  ASSERT_FALSE(res31.has_value());
  EXPECT_EQ(res31.error().code, ErrorCode::unexpected_field);
}

TEST(OascppOpenApi32, supports_media_type_item_schema_in_3_2_and_rejects_in_3_1) {
  auto doc32 = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"info", Json::object({{"title", "Stream API"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/events",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "streamEvents"},
                     {"responses",
                      Json::object({
                          {"200",
                           Json::object({
                               {"description", "Event stream"},
                               {"content",
                                Json::object({
                                    {"application/jsonl",
                                     Json::object({
                                         {"itemSchema",
                                          Json::object({
                                              {"type", "object"},
                                              {"properties", Json::object({{"seq", Json::object({{"type", "integer"}})}})},
                                              {"required", Json::array({"seq"})},
                                          })},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
  }));

  const auto compiled = oa::Document::compile(std::move(doc32));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  const oa::Operation* op = doc.find_operation("streamEvents");
  ASSERT_NE(op, nullptr);
  const oa::Response* resp = op->find_response(200);
  ASSERT_NE(resp, nullptr);
  const oa::MediaType* mt = resp->find_media_type("application/jsonl");
  ASSERT_NE(mt, nullptr);
  EXPECT_NE(mt->item_schema, js::no_schema);

  const auto good_item = make_document(Json::object({{"seq", 1}}));
  const auto bad_item = make_document(Json::object({{"seq", "one"}}));
  EXPECT_TRUE(js::validate(doc.schemas(), mt->item_schema, good_item.root()).ok());
  EXPECT_FALSE(js::validate(doc.schemas(), mt->item_schema, bad_item.root()).ok());

  // Reject itemSchema in OpenAPI 3.1.0.
  auto doc31 = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Old"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/events",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "streamEvents"},
                     {"responses",
                      Json::object({
                          {"200",
                           Json::object({
                               {"description", "Event stream"},
                               {"content",
                                Json::object({
                                    {"application/jsonl",
                                     Json::object({
                                         {"itemSchema", Json::object({{"type", "string"}})},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
  }));
  const auto res31 = oa::Document::compile(std::move(doc31));
  ASSERT_FALSE(res31.has_value());
  EXPECT_EQ(res31.error().code, ErrorCode::unexpected_field);
}

TEST(OascppOpenApi32, supports_querystring_parameter_and_validates_constraints) {
  auto doc32 = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"info", Json::object({{"title", "QueryString API"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/items",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "listItems"},
                     {"parameters",
                      Json::array({
                          Json::object({
                              {"name", "filter"},
                              {"in", "querystring"},
                              {"content",
                               Json::object({
                                   {"application/x-www-form-urlencoded",
                                    Json::object({
                                        {"schema",
                                         Json::object({
                                             {"type", "object"},
                                             {"properties",
                                              Json::object({{"limit", Json::object({{"type", "integer"}})}})},
                                         })},
                                    })},
                               })},
                          }),
                      })},
                     {"responses", Json::object({{"200", Json::object({{"description", "OK"}})}})},
                 })},
            })},
       })},
  }));

  const auto compiled = oa::Document::compile(std::move(doc32));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();
  const oa::Operation* op = doc.find_operation("listItems");
  ASSERT_NE(op, nullptr);
  ASSERT_EQ(op->parameters.size(), 1u);
  EXPECT_EQ(op->parameters[0].location, "querystring");
  EXPECT_NE(op->parameters[0].schema, js::no_schema);

  const auto good_qs = make_document(Json::object({{"limit", 10}}));
  const auto bad_qs = make_document(Json::object({{"limit", "ten"}}));
  EXPECT_TRUE(js::validate(doc.schemas(), op->parameters[0].schema, good_qs.root()).ok());
  EXPECT_FALSE(js::validate(doc.schemas(), op->parameters[0].schema, bad_qs.root()).ok());

  // Reject coexistence of in: query and in: querystring on the same operation.
  {
    auto both_op = make_document(Json::object({
        {"openapi", "3.2.0"},
        {"info", Json::object({{"title", "Conflict"}, {"version", "1.0.0"}})},
        {"paths",
         Json::object({
             {"/items",
              Json::object({
                  {"get",
                   Json::object({
                       {"parameters",
                        Json::array({
                            Json::object({{"name", "a"}, {"in", "query"}}),
                            Json::object({{"name", "b"}, {"in", "querystring"}}),
                        })},
                       {"responses", Json::object({{"200", Json::object({{"description", "OK"}})}})},
                   })},
              })},
         })},
    }));
    const auto res = oa::Document::compile(std::move(both_op));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
  }

  // Reject coexistence when in: query is path-level and in: querystring is operation-level.
  {
    auto path_and_op = make_document(Json::object({
        {"openapi", "3.2.0"},
        {"info", Json::object({{"title", "PathConflict"}, {"version", "1.0.0"}})},
        {"paths",
         Json::object({
             {"/items",
              Json::object({
                  {"parameters",
                   Json::array({
                       Json::object({{"name", "a"}, {"in", "query"}}),
                   })},
                  {"get",
                   Json::object({
                       {"parameters",
                        Json::array({
                            Json::object({{"name", "b"}, {"in", "querystring"}}),
                        })},
                       {"responses", Json::object({{"200", Json::object({{"description", "OK"}})}})},
                   })},
              })},
         })},
    }));
    const auto res = oa::Document::compile(std::move(path_and_op));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
  }

  // Reject in: querystring in OpenAPI 3.1.0.
  {
    auto doc31 = make_document(Json::object({
        {"openapi", "3.1.0"},
        {"info", Json::object({{"title", "Old"}, {"version", "1.0.0"}})},
        {"paths",
         Json::object({
             {"/items",
              Json::object({
                  {"get",
                   Json::object({
                       {"parameters",
                        Json::array({
                            Json::object({{"name", "filter"}, {"in", "querystring"}}),
                        })},
                       {"responses", Json::object({{"200", Json::object({{"description", "OK"}})}})},
                   })},
              })},
         })},
    }));
    const auto res = oa::Document::compile(std::move(doc31));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
  }
}

struct LogEntry {
  std::optional<std::int64_t> id;
  std::string message;
  std::string level;
};

struct StreamEvent {
  std::int64_t seq = 0;
  std::string type;
  std::optional<std::string> internal_token;
};

oascpp::ParsedDocument make_streaming_3_2_doc() {
  return make_document(Json::object({
      {"openapi", "3.2.0"},
      {"info", Json::object({{"title", "Streaming API"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/logs",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "ingestLogs"},
                     {"requestBody",
                      Json::object({
                          {"required", true},
                          {"content",
                           Json::object({
                               {"application/jsonl",
                                Json::object({
                                    {"itemSchema",
                                     Json::object({
                                         {"type", "object"},
                                         {"properties",
                                          Json::object({
                                              {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                                              {"message", Json::object({{"type", "string"}, {"minLength", 1}})},
                                              {"level", Json::object({{"type", "string"}, {"default", "info"}})},
                                          })},
                                         {"required", Json::array({"message"})},
                                     })},
                                })},
                               {"application/json",
                                Json::object({
                                    {"schema", Json::object({{"type", "object"}})},
                                })},
                           })},
                      })},
                     {"responses", Json::object({{"202", Json::object({{"description", "Accepted"}})}})},
                 })},
            })},
           {"/events",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "streamEvents"},
                     {"responses",
                      Json::object({
                          {"200",
                           Json::object({
                               {"description", "Event stream"},
                               {"content",
                                Json::object({
                                    {"text/event-stream",
                                     Json::object({
                                         {"itemSchema",
                                          Json::object({
                                              {"type", "object"},
                                              {"properties",
                                               Json::object({
                                                   {"seq", Json::object({{"type", "integer"}})},
                                                   {"type", Json::object({{"type", "string"}})},
                                                   {"internal_token",
                                                    Json::object({{"type", "string"}, {"writeOnly", true}})},
                                               })},
                                              {"required", Json::array({"seq", "type"})},
                                          })},
                                     })},
                                    {"application/json",
                                     Json::object({
                                         {"schema", Json::object({{"type", "object"}})},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
  }));
}

TEST(OascppOpenApi32, validates_and_decodes_streaming_request_items) {
  const auto compiled = oa::Document::compile(make_streaming_3_2_doc());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, LogEntry, oascpp::field("id", &LogEntry::id),
                          oascpp::field("message", &LogEntry::message), oascpp::field("level", &LogEntry::level))
                  .has_value());

  const auto valid_item = make_document(Json::object({{"message", "service started"}}));
  const auto valid_with_level = make_document(Json::object({{"message", "disk low"}, {"level", "warn"}}));
  const auto readonly_item = make_document(Json::object({{"id", 101}, {"message", "tampered"}}));
  const auto bad_item = make_document(Json::object({{"message", ""}}));

  // validate_request_item (operationId and method+path overloads)
  EXPECT_TRUE(doc.validate_request_item("ingestLogs", "application/jsonl", valid_item.root()).ok());
  EXPECT_TRUE(doc.validate_request_item("POST", "/logs", "application/jsonl; charset=utf-8", valid_item.root()).ok());
  EXPECT_FALSE(doc.validate_request_item("ingestLogs", "application/jsonl", bad_item.root()).ok());

  const auto ro_val_id = doc.validate_request_item("ingestLogs", "application/jsonl", readonly_item.root());
  EXPECT_FALSE(ro_val_id.ok());
  EXPECT_EQ(ro_val_id.first_error_code(), ErrorCode::object_read_only_property);

  const auto ro_val_route = doc.validate_request_item("POST", "/logs", "application/jsonl", readonly_item.root());
  EXPECT_FALSE(ro_val_route.ok());
  EXPECT_EQ(ro_val_route.first_error_code(), ErrorCode::object_read_only_property);

  // decode_request_item<T> (operationId overload, including default fallback)
  const auto dec_by_id =
      doc.decode_request_item<LogEntry>("ingestLogs", "application/jsonl", valid_item.root(), bindings);
  ASSERT_TRUE(dec_by_id.has_value());
  EXPECT_FALSE(dec_by_id.value().id.has_value());
  EXPECT_EQ(dec_by_id.value().message, "service started");
  EXPECT_EQ(dec_by_id.value().level, "info");

  // decode_request_item<T> (method+path overload)
  const auto dec_by_route = doc.decode_request_item<LogEntry>("post", "/logs", "application/jsonl; charset=utf-8",
                                                              valid_with_level.root(), bindings);
  ASSERT_TRUE(dec_by_route.has_value());
  EXPECT_FALSE(dec_by_route.value().id.has_value());
  EXPECT_EQ(dec_by_route.value().message, "disk low");
  EXPECT_EQ(dec_by_route.value().level, "warn");

  // readOnly rejection in decode_request_item<T>
  const auto dec_ro =
      doc.decode_request_item<LogEntry>("POST", "/logs", "application/jsonl", readonly_item.root(), bindings);
  ASSERT_FALSE(dec_ro.has_value());
  EXPECT_EQ(dec_ro.diagnostics().first_error_code(), ErrorCode::object_read_only_property);

  // Media type without itemSchema -> schema_invalid
  const auto no_item_val = doc.validate_request_item("ingestLogs", "application/json", valid_item.root());
  EXPECT_FALSE(no_item_val.ok());
  EXPECT_EQ(no_item_val.first_error_code(), ErrorCode::schema_invalid);

  const auto no_item_dec =
      doc.decode_request_item<LogEntry>("ingestLogs", "application/json", valid_item.root(), bindings);
  ASSERT_FALSE(no_item_dec.has_value());
  EXPECT_EQ(no_item_dec.diagnostics().first_error_code(), ErrorCode::schema_invalid);
}

TEST(OascppOpenApi32, validates_and_decodes_streaming_response_items) {
  const auto compiled = oa::Document::compile(make_streaming_3_2_doc());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, StreamEvent, oascpp::field("seq", &StreamEvent::seq),
                          oascpp::field("type", &StreamEvent::type),
                          oascpp::field("internal_token", &StreamEvent::internal_token))
                  .has_value());

  const auto valid_event = make_document(Json::object({{"seq", 42}, {"type", "heartbeat"}}));
  const auto writeonly_event =
      make_document(Json::object({{"seq", 43}, {"type", "secret"}, {"internal_token", "tok_xyz"}}));
  const auto bad_event = make_document(Json::object({{"seq", "forty-two"}, {"type", "heartbeat"}}));

  // validate_response_item (operationId and method+path overloads)
  EXPECT_TRUE(doc.validate_response_item("streamEvents", 200, "text/event-stream", valid_event.root()).ok());
  EXPECT_TRUE(
      doc.validate_response_item("GET", "/events", 200, "text/event-stream; charset=utf-8", valid_event.root()).ok());
  EXPECT_FALSE(doc.validate_response_item("streamEvents", 200, "text/event-stream", bad_event.root()).ok());

  const auto wo_val_id = doc.validate_response_item("streamEvents", 200, "text/event-stream", writeonly_event.root());
  EXPECT_FALSE(wo_val_id.ok());
  EXPECT_EQ(wo_val_id.first_error_code(), ErrorCode::object_write_only_property);

  const auto wo_val_route =
      doc.validate_response_item("GET", "/events", 200, "text/event-stream", writeonly_event.root());
  EXPECT_FALSE(wo_val_route.ok());
  EXPECT_EQ(wo_val_route.first_error_code(), ErrorCode::object_write_only_property);

  // decode_response_item<T> (operationId overload)
  const auto dec_by_id =
      doc.decode_response_item<StreamEvent>("streamEvents", 200, "text/event-stream", valid_event.root(), bindings);
  ASSERT_TRUE(dec_by_id.has_value());
  EXPECT_EQ(dec_by_id.value().seq, 42);
  EXPECT_EQ(dec_by_id.value().type, "heartbeat");
  EXPECT_FALSE(dec_by_id.value().internal_token.has_value());

  // decode_response_item<T> (method+path overload)
  const auto dec_by_route = doc.decode_response_item<StreamEvent>(
      "get", "/events", 200, "text/event-stream; charset=utf-8", valid_event.root(), bindings);
  ASSERT_TRUE(dec_by_route.has_value());
  EXPECT_EQ(dec_by_route.value().seq, 42);
  EXPECT_EQ(dec_by_route.value().type, "heartbeat");
  EXPECT_FALSE(dec_by_route.value().internal_token.has_value());

  // writeOnly rejection in decode_response_item<T>
  const auto dec_wo = doc.decode_response_item<StreamEvent>("streamEvents", 200, "text/event-stream",
                                                            writeonly_event.root(), bindings);
  ASSERT_FALSE(dec_wo.has_value());
  EXPECT_EQ(dec_wo.diagnostics().first_error_code(), ErrorCode::object_write_only_property);

  // Media type without itemSchema -> schema_invalid
  const auto no_item_val_id = doc.validate_response_item("streamEvents", 200, "application/json", valid_event.root());
  EXPECT_FALSE(no_item_val_id.ok());
  EXPECT_EQ(no_item_val_id.first_error_code(), ErrorCode::schema_invalid);

  const auto no_item_val_route =
      doc.validate_response_item("GET", "/events", 200, "application/json", valid_event.root());
  EXPECT_FALSE(no_item_val_route.ok());
  EXPECT_EQ(no_item_val_route.first_error_code(), ErrorCode::schema_invalid);

  const auto no_item_dec_id =
      doc.decode_response_item<StreamEvent>("streamEvents", 200, "application/json", valid_event.root(), bindings);
  ASSERT_FALSE(no_item_dec_id.has_value());
  EXPECT_EQ(no_item_dec_id.diagnostics().first_error_code(), ErrorCode::schema_invalid);

  const auto no_item_dec_route =
      doc.decode_response_item<StreamEvent>("GET", "/events", 200, "application/json", valid_event.root(), bindings);
  ASSERT_FALSE(no_item_dec_route.has_value());
  EXPECT_EQ(no_item_dec_route.diagnostics().first_error_code(), ErrorCode::schema_invalid);
}

}  // namespace
