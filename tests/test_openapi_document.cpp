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

oascpp::ParsedDocument make_petstore_doc() {
  return make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({
                   {"title", "Petstore"},
                   {"summary", "Sample Petstore API"},
                   {"description", "A minimal OpenAPI 3.1 Petstore"},
                   {"version", "1.0.0"},
               })},
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"Pet",
                 Json::object({
                     {"type", "object"},
                     {"properties",
                      Json::object({
                          {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                          {"name", Json::object({{"type", "string"}, {"minLength", 1}})},
                          {"secret", Json::object({{"type", "string"}, {"writeOnly", true}})},
                      })},
                     {"required", Json::array({"name"})},
                 })},
                {"Error",
                 Json::object({
                     {"type", "object"},
                     {"properties",
                      Json::object({
                          {"code", Json::object({{"type", "integer"}})},
                          {"message", Json::object({{"type", "string"}})},
                      })},
                     {"required", Json::array({"code", "message"})},
                 })},
            })},
           {"parameters",
            Json::object({
                {"TraceHeader",
                 Json::object({
                     {"name", "X-Trace-Id"},
                     {"in", "header"},
                     {"required", false},
                     {"schema", Json::object({{"type", "string"}})},
                 })},
            })},
           {"requestBodies",
            Json::object({
                {"PetBody",
                 Json::object({
                     {"description", "Pet to create"},
                     {"required", true},
                     {"content",
                      Json::object({
                          {"application/json",
                           Json::object({
                               {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                           })},
                      })},
                 })},
            })},
           {"responses",
            Json::object({
                {"ClientError",
                 Json::object({
                     {"description", "Client error"},
                     {"content",
                      Json::object({
                          {"application/json",
                           Json::object({
                               {"schema", Json::object({{"$ref", "#/components/schemas/Error"}})},
                           })},
                      })},
                 })},
                {"DefaultError",
                 Json::object({
                     {"description", "Unexpected error"},
                     {"content",
                      Json::object({
                          {"application/json",
                           Json::object({
                               {"schema", Json::object({{"$ref", "#/components/schemas/Error"}})},
                           })},
                      })},
                 })},
            })},
       })},
      {"paths",
       Json::object({
           {"/pets",
            Json::object({
                {"summary", "Pet collection"},
                {"parameters",
                 Json::array({
                     Json::object({{"$ref", "#/components/parameters/TraceHeader"}}),
                     Json::object({
                         {"name", "limit"},
                         {"in", "query"},
                         {"required", false},
                         {"schema", Json::object({{"type", "integer"}, {"minimum", 1}})},
                     }),
                 })},
                {"get",
                 Json::object({
                     {"operationId", "listPets"},
                     {"summary", "List pets"},
                     {"parameters",
                      Json::array({
                          Json::object({
                              {"name", "limit"},
                              {"in", "query"},
                              {"required", true},
                              {"schema", Json::object({{"type", "integer"}, {"minimum", 1}, {"maximum", 100}})},
                          }),
                      })},
                     {"responses",
                      Json::object({
                          {"200",
                           Json::object({
                               {"description", "A list of pets"},
                               {"content",
                                Json::object({
                                    {"application/json",
                                     Json::object({
                                         {"schema",
                                          Json::object({
                                              {"type", "array"},
                                              {"items", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                                          })},
                                     })},
                                })},
                           })},
                      })},
                 })},
                {"post",
                 Json::object({
                     {"operationId", "createPet"},
                     {"requestBody", Json::object({{"$ref", "#/components/requestBodies/PetBody"}})},
                     {"responses",
                      Json::object({
                          {"201",
                           Json::object({
                               {"description", "Created"},
                               {"content",
                                Json::object({
                                    {"application/json",
                                     Json::object({
                                         {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                                     })},
                                })},
                           })},
                          {"4XX", Json::object({{"$ref", "#/components/responses/ClientError"}})},
                          {"default", Json::object({{"$ref", "#/components/responses/DefaultError"}})},
                      })},
                 })},
            })},
       })},
  }));
}

TEST(OascppOpenApiDocument, compiles_petstore_and_validates_requests_and_responses) {
  auto compiled = oa::Document::compile(make_petstore_doc());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  EXPECT_TRUE(doc.valid());
  EXPECT_EQ(doc.spec_version(), oa::SpecVersion::openapi_3_1);
  EXPECT_EQ(doc.openapi_version(), "3.1.0");
  EXPECT_EQ(doc.info().title, "Petstore");
  EXPECT_EQ(doc.info().summary, "Sample Petstore API");
  EXPECT_EQ(doc.info().version, "1.0.0");

  EXPECT_NE(doc.find_schema("Pet"), js::no_schema);
  EXPECT_NE(doc.find_schema("Error"), js::no_schema);
  EXPECT_EQ(doc.find_schema("Missing"), js::no_schema);

  const oa::Operation* list_op = doc.find_operation("listPets");
  ASSERT_NE(list_op, nullptr);
  EXPECT_EQ(list_op, doc.find_operation("GET", "/pets"));
  ASSERT_EQ(list_op->parameters.size(), 2u);
  EXPECT_EQ(list_op->parameters[0].name, "X-Trace-Id");
  EXPECT_EQ(list_op->parameters[0].location, "header");
  EXPECT_FALSE(list_op->parameters[0].required);
  EXPECT_EQ(list_op->parameters[1].name, "limit");
  EXPECT_EQ(list_op->parameters[1].location, "query");
  // Operation-level parameter overrides path-level parameter with same (name, location).
  EXPECT_TRUE(list_op->parameters[1].required);

  const oa::Operation* create_op = doc.find_operation("createPet");
  ASSERT_NE(create_op, nullptr);
  EXPECT_EQ(create_op, doc.find_operation("post", "/pets"));
  ASSERT_TRUE(create_op->request_body.has_value());
  EXPECT_TRUE(create_op->request_body->required);

  // Request body validation: accepts writeOnly, strips "; charset=utf-8".
  const auto valid_req = make_document(Json::object({{"name", "Fido"}, {"secret", "top"}}));
  EXPECT_TRUE(doc.validate_request_body("createPet", "application/json; charset=utf-8", valid_req.root()).ok());
  EXPECT_TRUE(doc.validate_request_body("POST", "/pets", "APPLICATION/JSON; charset=utf-8", valid_req.root()).ok());

  // Request body validation: AccessMode::request rejects readOnly property.
  const auto readonly_req = make_document(Json::object({{"id", 1}, {"name", "Fido"}}));
  const auto req_res = doc.validate_request_body("createPet", "application/json", readonly_req.root());
  EXPECT_FALSE(req_res.ok());
  EXPECT_EQ(req_res.first_error_code(), ErrorCode::object_read_only_property);

  // Response body validation: accepts readOnly on exact status 201.
  const auto valid_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}}));
  EXPECT_TRUE(doc.validate_response_body("createPet", 201, "application/json", valid_resp.root()).ok());
  EXPECT_TRUE(doc.validate_response_body("post", "/pets", 201, "application/json; charset=utf-8", valid_resp.root()).ok());

  // Response body validation: AccessMode::response rejects writeOnly property.
  const auto writeonly_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}, {"secret", "leak"}}));
  const auto resp_res = doc.validate_response_body("createPet", 201, "application/json", writeonly_resp.root());
  EXPECT_FALSE(resp_res.ok());
  EXPECT_EQ(resp_res.first_error_code(), ErrorCode::object_write_only_property);

  // Response status matching: 404 -> 4XX, 500 -> default.
  const auto err_body = make_document(Json::object({{"code", 404}, {"message", "not found"}}));
  EXPECT_TRUE(doc.validate_response_body("createPet", 404, "application/json", err_body.root()).ok());
  EXPECT_TRUE(doc.validate_response_body("createPet", 500, "application/json", err_body.root()).ok());

  const auto bad_err_body = make_document(Json::object({{"code", "not-an-int"}}));
  EXPECT_FALSE(doc.validate_response_body("createPet", 404, "application/json", bad_err_body.root()).ok());

  // Lookup and routing error codes.
  const auto missing_op = doc.validate_request_body("noSuchOp", "application/json", valid_req.root());
  EXPECT_FALSE(missing_op.ok());
  EXPECT_EQ(missing_op.first_error_code(), ErrorCode::route_not_found);

  const auto no_body_op = doc.validate_request_body("listPets", "application/json", valid_req.root());
  EXPECT_FALSE(no_body_op.ok());
  EXPECT_EQ(no_body_op.first_error_code(), ErrorCode::request_body_missing);

  const auto bad_mt = doc.validate_request_body("createPet", "text/plain", valid_req.root());
  EXPECT_FALSE(bad_mt.ok());
  EXPECT_EQ(bad_mt.first_error_code(), ErrorCode::media_type_unsupported);

  const auto unmatched_status = doc.validate_response_body("listPets", 404, "application/json", err_body.root());
  EXPECT_FALSE(unmatched_status.ok());
  EXPECT_EQ(unmatched_status.first_error_code(), ErrorCode::response_status_unmatched);
}

TEST(OascppOpenApiDocument, rejects_unsupported_openapi_version_2_0) {
  for (const char* unsupported_ver : {"2.0", "4.0.0"}) {
    auto doc = make_document(Json::object({
        {"openapi", unsupported_ver},
        {"info", Json::object({{"title", "Old"}, {"version", "1.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value()) << unsupported_ver;
    EXPECT_EQ(res.error().code, ErrorCode::unsupported_dialect) << unsupported_ver;
  }
}

TEST(OascppOpenApiDocument, rejects_missing_info_title) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"version", "1.0"}})},
      {"paths", Json::object({})},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, ErrorCode::missing_field);
}

TEST(OascppOpenApiDocument, rejects_path_not_starting_with_slash) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "BadPath"}, {"version", "1.0"}})},
      {"paths", Json::object({{"pets", Json::object({})}})},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
}

TEST(OascppOpenApiDocument, rejects_duplicate_operation_id) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "DupOp"}, {"version", "1.0"}})},
      {"paths",
       Json::object({
           {"/a", Json::object({{"get", Json::object({{"operationId", "sameOp"}})}})},
           {"/b", Json::object({{"post", Json::object({{"operationId", "sameOp"}})}})},
       })},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, ErrorCode::invalid_value);
}

TEST(OascppOpenApiDocument, rejects_circular_openapi_ref) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Cycle"}, {"version", "1.0"}})},
      {"components",
       Json::object({
           {"requestBodies",
            Json::object({
                {"A", Json::object({{"$ref", "#/components/requestBodies/B"}})},
                {"B", Json::object({{"$ref", "#/components/requestBodies/A"}})},
            })},
       })},
      {"paths",
       Json::object({
           {"/cycle",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "cycleOp"},
                     {"requestBody", Json::object({{"$ref", "#/components/requestBodies/A"}})},
                 })},
            })},
       })},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, ErrorCode::circular_reference);
}

TEST(OascppOpenApiDocument, resolves_external_ref_via_schema_registry) {
  auto external = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"Widget",
                 Json::object({
                     {"type", "object"},
                     {"properties", Json::object({{"sku", Json::object({{"type", "string"}, {"minLength", 3}})}})},
                     {"required", Json::array({"sku"})},
                 })},
            })},
           {"requestBodies",
            Json::object({
                {"WidgetBody",
                 Json::object({
                     {"required", true},
                     {"content",
                      Json::object({
                          {"application/json",
                           Json::object({
                               {"schema", Json::object({{"$ref", "#/components/schemas/Widget"}})},
                           })},
                      })},
                 })},
            })},
       })},
  })));

  js::SchemaRegistry registry;
  ASSERT_TRUE(registry.add("https://example.com/common.json", external).has_value());

  auto root = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Widgets"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/widgets",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "createWidget"},
                     {"requestBody",
                      Json::object({{"$ref", "https://example.com/common.json#/components/requestBodies/WidgetBody"}})},
                     {"responses",
                      Json::object({
                          {"201",
                           Json::object({
                               {"description", "Created"},
                               {"content",
                                Json::object({
                                    {"application/json",
                                     Json::object({
                                         {"schema",
                                          Json::object({{"$ref", "https://example.com/common.json#/components/schemas/Widget"}})},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
  }));

  oa::CompileOptions options;
  options.registry = &registry;
  options.base_uri = "https://example.com/api.json";

  const auto compiled = oa::Document::compile(std::move(root), options);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  const auto ok_widget = make_document(Json::object({{"sku", "ABC-123"}}));
  const auto bad_widget = make_document(Json::object({{"sku", "A"}}));
  EXPECT_TRUE(doc.validate_request_body("createWidget", "application/json", ok_widget.root()).ok());
  EXPECT_FALSE(doc.validate_request_body("createWidget", "application/json", bad_widget.root()).ok());
  EXPECT_TRUE(doc.validate_response_body("createWidget", 201, "application/json", ok_widget.root()).ok());
  EXPECT_FALSE(doc.validate_response_body("createWidget", 201, "application/json", bad_widget.root()).ok());
}

TEST(OascppOpenApiDocument, compiles_valid_document_with_zero_schemas) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "HealthOnly"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/health",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "health"},
                     {"responses", Json::object({{"204", Json::object({{"description", "No Content"}})}})},
                 })},
            })},
       })},
  }));
  const auto compiled = oa::Document::compile(std::move(doc));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  EXPECT_TRUE(compiled.value().valid());
  ASSERT_NE(compiled.value().find_operation("health"), nullptr);
}

TEST(OascppOpenApiDocument, supports_and_validates_json_schema_dialect) {
  auto doc_2020 = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"jsonSchemaDialect", "https://json-schema.org/draft/2020-12/schema"},
      {"info", Json::object({{"title", "Dialect2020"}, {"version", "1.0.0"}})},
      {"components", Json::object({{"schemas", Json::object({{"Name", Json::object({{"type", "string"}})}})}})},
  }));
  const auto compiled_2020 = oa::Document::compile(std::move(doc_2020));
  ASSERT_TRUE(compiled_2020.has_value()) << compiled_2020.error().message;
  EXPECT_EQ(compiled_2020.value().schemas().profile().dialect, js::Dialect::draft2020_12);

  auto doc_http_2020 = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"jsonSchemaDialect", "http://json-schema.org/draft/2020-12/schema"},
      {"info", Json::object({{"title", "DialectHttp2020"}, {"version", "1.0.0"}})},
      {"components", Json::object({{"schemas", Json::object({{"Name", Json::object({{"type", "string"}})}})}})},
  }));
  const auto compiled_http_2020 = oa::Document::compile(std::move(doc_http_2020));
  ASSERT_TRUE(compiled_http_2020.has_value()) << compiled_http_2020.error().message;
  EXPECT_EQ(compiled_http_2020.value().schemas().profile().dialect, js::Dialect::draft2020_12);

  auto doc_unsupported = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"jsonSchemaDialect", "http://json-schema.org/draft-07/schema#"},
      {"info", Json::object({{"title", "UnsupportedDialect"}, {"version", "1.0.0"}})},
      {"paths", Json::object({})},
  }));
  const auto res_unsupported = oa::Document::compile(std::move(doc_unsupported));
  ASSERT_FALSE(res_unsupported.has_value());
  EXPECT_EQ(res_unsupported.error().code, ErrorCode::unsupported_dialect);

  auto doc_non_string = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"jsonSchemaDialect", 42},
      {"info", Json::object({{"title", "BadDialectType"}, {"version", "1.0.0"}})},
      {"paths", Json::object({})},
  }));
  const auto res_non_string = oa::Document::compile(std::move(doc_non_string));
  ASSERT_FALSE(res_non_string.has_value());
  EXPECT_EQ(res_non_string.error().code, ErrorCode::invalid_type);
}

TEST(OascppOpenApiDocument, resolves_external_ref_via_document_loader) {
  auto external = std::make_shared<const oascpp::ParsedDocument>(make_document(Json::object({
      {"components",
       Json::object({
           {"responses",
            Json::object({
                {"Pong",
                 Json::object({
                     {"description", "Pong response"},
                     {"content",
                      Json::object({
                          {"application/json",
                           Json::object({
                               {"schema", Json::object({{"type", "object"},
                                                        {"properties", Json::object({{"ok", Json::object({{"type", "boolean"}})}})},
                                                        {"required", Json::array({"ok"})}})},
                           })},
                      })},
                 })},
            })},
       })},
  })));

  int loader_calls = 0;
  oa::CompileOptions options;
  options.base_uri = "https://example.com/root.json";
  options.document_loader = [&](std::string_view uri) -> oascpp::Result<std::shared_ptr<const oascpp::ParsedDocument>> {
    ++loader_calls;
    if (uri == "https://example.com/shared.json") {
      return external;
    }
    return oascpp::Error{ErrorCode::unresolved_reference, "not found"};
  };

  auto root = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "LoaderTest"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/ping",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "ping"},
                     {"responses",
                      Json::object({
                          {"200", Json::object({{"$ref", "shared.json#/components/responses/Pong"}})},
                      })},
                 })},
            })},
       })},
  }));

  const auto compiled = oa::Document::compile(std::move(root), options);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  EXPECT_EQ(loader_calls, 1);

  const auto ok_body = make_document(Json::object({{"ok", true}}));
  const auto bad_body = make_document(Json::object({{"ok", "yes"}}));
  EXPECT_TRUE(compiled.value().validate_response_body("ping", 200, "application/json", ok_body.root()).ok());
  EXPECT_FALSE(compiled.value().validate_response_body("ping", 200, "application/json", bad_body.root()).ok());
}

TEST(OascppOpenApiDocument, resolves_ref_on_path_item) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "PathItemRef"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"pathItems",
            Json::object({
                {"ItemsPath",
                 Json::object({
                     {"summary", "Items resource"},
                     {"get",
                      Json::object({
                          {"operationId", "getItems"},
                          {"responses",
                           Json::object({
                               {"200",
                                Json::object({
                                    {"description", "Items"},
                                    {"content",
                                     Json::object({
                                         {"application/json",
                                          Json::object({
                                              {"schema", Json::object({{"type", "array"}, {"items", Json::object({{"type", "string"}})}})},
                                          })},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
      {"paths",
       Json::object({
           {"/items", Json::object({{"$ref", "#/components/pathItems/ItemsPath"}})},
       })},
  }));

  const auto compiled = oa::Document::compile(std::move(doc));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::PathItem* path = compiled.value().find_path("/items");
  ASSERT_NE(path, nullptr);
  EXPECT_EQ(path->summary, "Items resource");
  ASSERT_NE(compiled.value().find_operation("getItems"), nullptr);
  EXPECT_TRUE(
      compiled.value().validate_response_body("GET", "/items", 200, "application/json", make_document(Json::array({"a", "b"})).root()).ok());
  EXPECT_FALSE(
      compiled.value().validate_response_body("GET", "/items", 200, "application/json", make_document(Json::array({1})).root()).ok());
}

TEST(OascppOpenApiDocument, rejects_malformed_openapi_version_and_missing_info_version_and_bad_webhooks) {
  for (const char* bad_ver : {"3.1.", "3.1.abc"}) {
    auto doc = make_document(Json::object({
        {"openapi", bad_ver},
        {"info", Json::object({{"title", "BadVer"}, {"version", "1.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value()) << bad_ver;
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value) << bad_ver;
  }

  auto missing_ver = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "NoVersion"}})},
      {"paths", Json::object({})},
  }));
  const auto res_missing_ver = oa::Document::compile(std::move(missing_ver));
  ASSERT_FALSE(res_missing_ver.has_value());
  EXPECT_EQ(res_missing_ver.error().code, ErrorCode::missing_field);

  auto bad_webhooks = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "BadWebhooks"}, {"version", "1.0"}})},
      {"webhooks", Json::array({})},
  }));
  const auto res_webhooks = oa::Document::compile(std::move(bad_webhooks));
  ASSERT_FALSE(res_webhooks.has_value());
  EXPECT_EQ(res_webhooks.error().code, ErrorCode::invalid_type);
}

TEST(OascppOpenApiDocument, source_view_works_for_zero_schema_external_ref) {
  auto external = std::make_shared<const oascpp::ParsedDocument>(make_document(Json::object({
      {"components",
       Json::object({
           {"pathItems",
            Json::object({
                {"HealthPath",
                 Json::object({
                     {"get",
                      Json::object({
                          {"operationId", "extHealth"},
                          {"x-owner", "platform"},
                          {"responses",
                           Json::object({
                               {"204", Json::object({{"description", "No Content"}, {"x-tag", "ok"}})},
                           })},
                      })},
                 })},
            })},
       })},
  })));

  js::SchemaRegistry registry;
  ASSERT_TRUE(registry.add("https://example.com/health.json", external).has_value());

  auto root = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "ZeroSchemaExt"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/health", Json::object({{"$ref", "https://example.com/health.json#/components/pathItems/HealthPath"}})},
       })},
  }));

  oa::CompileOptions options;
  options.registry = &registry;
  const auto compiled = oa::Document::compile(std::move(root), options);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  // Release our local shared_ptr and registry copy to prove Document owns the external doc.
  external.reset();
  registry = js::SchemaRegistry{};

  const oa::Operation* op = compiled.value().find_operation("extHealth");
  ASSERT_NE(op, nullptr);
  const oascpp::ValueView op_src = compiled.value().source_view(op->source);
  ASSERT_TRUE(op_src.valid());
  EXPECT_EQ(op_src.find("x-owner").as_string(), "platform");

  const oa::Response* resp = op->find_response(204);
  ASSERT_NE(resp, nullptr);
  const oascpp::ValueView resp_src = compiled.value().source_view(resp->source);
  ASSERT_TRUE(resp_src.valid());
  EXPECT_EQ(resp_src.find("x-tag").as_string(), "ok");
}

struct PetDto {
  std::optional<int> id;
  std::string name;
  std::string status;
  std::optional<std::string> secret;
};

struct TrackedName {
  std::string value;
};

struct PetWithTrackedName {
  TrackedName name;
};

oascpp::ParsedDocument make_petstore_with_defaults_doc() {
  return make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "PetstoreDecode"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"Pet",
                 Json::object({
                     {"type", "object"},
                     {"properties",
                      Json::object({
                          {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                          {"name", Json::object({{"type", "string"}, {"minLength", 2}})},
                          {"status", Json::object({{"type", "string"}, {"default", "available"}})},
                          {"secret", Json::object({{"type", "string"}, {"writeOnly", true}})},
                      })},
                     {"required", Json::array({"name"})},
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
                          {"required", true},
                          {"content",
                           Json::object({
                               {"application/json",
                                Json::object({
                                    {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                                })},
                           })},
                      })},
                     {"responses",
                      Json::object({
                          {"201",
                           Json::object({
                               {"description", "Created"},
                               {"content",
                                Json::object({
                                    {"application/json",
                                     Json::object({
                                         {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
  }));
}

TEST(OascppOpenApiDocument, decode_request_body_validates_and_decodes_with_defaults) {
  auto compiled = oa::Document::compile(make_petstore_with_defaults_doc());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, PetDto, oascpp::field("id", &PetDto::id), oascpp::field("name", &PetDto::name),
                          oascpp::field("status", &PetDto::status), oascpp::field("secret", &PetDto::secret))
                  .has_value());

  // Valid request: status omitted -> populated from schema default "available".
  const auto valid_req = make_document(Json::object({{"name", "Fido"}, {"secret", "top-secret"}}));

  const auto by_id = doc.decode_request_body<PetDto>("createPet", "application/json; charset=utf-8", valid_req.root(),
                                                     bindings);
  ASSERT_TRUE(by_id.has_value());
  EXPECT_FALSE(by_id.value().id.has_value());
  EXPECT_EQ(by_id.value().name, "Fido");
  EXPECT_EQ(by_id.value().status, "available");
  ASSERT_TRUE(by_id.value().secret.has_value());
  EXPECT_EQ(*by_id.value().secret, "top-secret");

  const auto by_route = doc.decode_request_body<PetDto>("POST", "/pets", "application/json", valid_req.root(), bindings);
  ASSERT_TRUE(by_route.has_value());
  EXPECT_EQ(by_route.value().name, "Fido");
  EXPECT_EQ(by_route.value().status, "available");

  // Schema violation: minLength failure returns diagnostics with exact JSON Pointer paths and skips decoding.
  int decoder_calls = 0;
  oascpp::Bindings tracked_bindings;
  ASSERT_TRUE(tracked_bindings
                  .bind_custom<TrackedName>([&](oascpp::ValueView v) -> oascpp::Result<TrackedName> {
                    ++decoder_calls;
                    return TrackedName{std::string(v.as_string())};
                  })
                  .has_value());
  ASSERT_TRUE(
      OASCPP_BIND(tracked_bindings, PetWithTrackedName, oascpp::field("name", &PetWithTrackedName::name)).has_value());

  const auto short_name_req = make_document(Json::object({{"name", "A"}}));
  const auto short_res =
      doc.decode_request_body<PetWithTrackedName>("createPet", "application/json", short_name_req.root(), tracked_bindings);
  ASSERT_FALSE(short_res.has_value());
  EXPECT_EQ(decoder_calls, 0);
  ASSERT_NE(short_res.diagnostics().first_error(), nullptr);
  EXPECT_EQ(short_res.diagnostics().first_error_code(), ErrorCode::string_min_length);
  EXPECT_EQ(short_res.diagnostics().first_error()->instance_path.to_string(), "/name");
  EXPECT_EQ(short_res.diagnostics().first_error()->schema_path.to_string(),
            "/components/schemas/Pet/properties/name/minLength");

  // Schema violation: readOnly property rejected under default AccessMode::request.
  const auto readonly_req = make_document(Json::object({{"id", 7}, {"name", "Fido"}}));
  const auto ro_res = doc.decode_request_body<PetDto>("POST", "/pets", "application/json", readonly_req.root(), bindings);
  ASSERT_FALSE(ro_res.has_value());
  ASSERT_NE(ro_res.diagnostics().first_error(), nullptr);
  EXPECT_EQ(ro_res.diagnostics().first_error_code(), ErrorCode::object_read_only_property);
  EXPECT_EQ(ro_res.diagnostics().first_error()->instance_path.to_string(), "/id");
  EXPECT_EQ(ro_res.diagnostics().first_error()->schema_path.to_string(), "/components/schemas/Pet/readOnly");

  // Unknown operation -> route_not_found.
  const auto unknown_op = doc.decode_request_body<PetDto>("missingOp", "application/json", valid_req.root(), bindings);
  ASSERT_FALSE(unknown_op.has_value());
  EXPECT_EQ(unknown_op.diagnostics().first_error_code(), ErrorCode::route_not_found);

  // Unsupported media type -> media_type_unsupported.
  const auto bad_mt = doc.decode_request_body<PetDto>("createPet", "text/plain", valid_req.root(), bindings);
  ASSERT_FALSE(bad_mt.has_value());
  EXPECT_EQ(bad_mt.diagnostics().first_error_code(), ErrorCode::media_type_unsupported);
}

TEST(OascppOpenApiDocument, decode_response_body_validates_and_decodes) {
  auto compiled = oa::Document::compile(make_petstore_with_defaults_doc());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, PetDto, oascpp::field("id", &PetDto::id), oascpp::field("name", &PetDto::name),
                          oascpp::field("status", &PetDto::status), oascpp::field("secret", &PetDto::secret))
                  .has_value());

  const auto valid_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}}));
  const auto by_id = doc.decode_response_body<PetDto>("createPet", 201, "application/json", valid_resp.root(), bindings);
  ASSERT_TRUE(by_id.has_value());
  ASSERT_TRUE(by_id.value().id.has_value());
  EXPECT_EQ(*by_id.value().id, 42);
  EXPECT_EQ(by_id.value().name, "Fido");
  EXPECT_EQ(by_id.value().status, "available");
  EXPECT_FALSE(by_id.value().secret.has_value());

  const auto by_route =
      doc.decode_response_body<PetDto>("post", "/pets", 201, "application/json; charset=utf-8", valid_resp.root(), bindings);
  ASSERT_TRUE(by_route.has_value());
  ASSERT_TRUE(by_route.value().id.has_value());
  EXPECT_EQ(*by_route.value().id, 42);
  EXPECT_EQ(by_route.value().name, "Fido");
  EXPECT_EQ(by_route.value().status, "available");

  // writeOnly property rejected under default AccessMode::response.
  const auto writeonly_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}, {"secret", "leak"}}));
  const auto wo_res =
      doc.decode_response_body<PetDto>("createPet", 201, "application/json", writeonly_resp.root(), bindings);
  ASSERT_FALSE(wo_res.has_value());
  ASSERT_NE(wo_res.diagnostics().first_error(), nullptr);
  EXPECT_EQ(wo_res.diagnostics().first_error_code(), ErrorCode::object_write_only_property);
  EXPECT_EQ(wo_res.diagnostics().first_error()->instance_path.to_string(), "/secret");
}

TEST(OascppOpenApiDocument, decode_schema_decodes_named_component_and_reports_unknown) {
  auto compiled = oa::Document::compile(make_petstore_with_defaults_doc());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, PetDto, oascpp::field("id", &PetDto::id), oascpp::field("name", &PetDto::name),
                          oascpp::field("status", &PetDto::status), oascpp::field("secret", &PetDto::secret))
                  .has_value());

  const auto pet = make_document(Json::object({{"id", 9}, {"name", "Rex"}, {"status", "adopted"}}));
  const auto decoded = doc.decode_schema<PetDto>("Pet", pet.root(), bindings);
  ASSERT_TRUE(decoded.has_value());
  ASSERT_TRUE(decoded.value().id.has_value());
  EXPECT_EQ(*decoded.value().id, 9);
  EXPECT_EQ(decoded.value().name, "Rex");
  EXPECT_EQ(decoded.value().status, "adopted");

  const auto missing = doc.decode_schema<PetDto>("NoSuchSchema", pet.root(), bindings);
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.diagnostics().first_error_code(), ErrorCode::schema_invalid);
}

struct Pet30 {
  std::optional<int> id;
  std::string name;
  std::optional<std::string> nickname;
  std::optional<double> weight;
};

TEST(OascppOpenApiDocument, compiles_openapi_3_0_document_and_validates_decodes_with_nullable_and_access_modes) {
  auto spec = make_document(Json::object({
      {"openapi", "3.0.3"},
      {"info", Json::object({{"title", "Petstore30"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"Pet",
                 Json::object({
                     {"type", "object"},
                     {"required", Json::array({"id", "name"})},
                     {"properties",
                      Json::object({
                          {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                          {"name", Json::object({{"type", "string"}})},
                          {"nickname", Json::object({{"type", "string"}, {"nullable", true}})},
                          {"weight", Json::object({{"type", "number"}, {"minimum", 0}, {"exclusiveMinimum", true}})},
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
                          {"required", true},
                          {"content",
                           Json::object({
                               {"application/json",
                                Json::object({
                                    {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                                })},
                           })},
                      })},
                     {"responses",
                      Json::object({
                          {"201",
                           Json::object({
                               {"description", "Created"},
                               {"content",
                                Json::object({
                                    {"application/json",
                                     Json::object({
                                         {"schema", Json::object({{"$ref", "#/components/schemas/Pet"}})},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
  }));

  auto compiled = oa::Document::compile(std::move(spec));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& api = compiled.value();

  EXPECT_TRUE(api.valid());
  EXPECT_EQ(api.spec_version(), oa::SpecVersion::openapi_3_0);
  EXPECT_EQ(api.openapi_version(), "3.0.3");
  EXPECT_EQ(api.schemas().profile().dialect, js::Dialect::openapi30);

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, Pet30, oascpp::field("id", &Pet30::id), oascpp::field("name", &Pet30::name),
                          oascpp::field("nickname", &Pet30::nickname), oascpp::field("weight", &Pet30::weight))
                  .has_value());

  // Valid request: readOnly `id` omitted despite being in `required`, nullable `nickname` is null, `weight` > 0.
  const auto valid_req = make_document(Json::object({
      {"name", "Milo"},
      {"nickname", nullptr},
      {"weight", 4.5},
  }));
  const auto req_ok = api.decode_request_body<Pet30>("createPet", "application/json", valid_req.root(), bindings);
  ASSERT_TRUE(req_ok.has_value());
  EXPECT_FALSE(req_ok.value().id.has_value());
  EXPECT_EQ(req_ok.value().name, "Milo");
  EXPECT_FALSE(req_ok.value().nickname.has_value());
  ASSERT_TRUE(req_ok.value().weight.has_value());
  EXPECT_DOUBLE_EQ(*req_ok.value().weight, 4.5);

  // Invalid request: weight == 0 violates OAS 3.0 boolean exclusiveMinimum: true with minimum: 0.
  const auto zero_weight_req = make_document(Json::object({
      {"name", "Milo"},
      {"weight", 0},
  }));
  const auto req_zero =
      api.decode_request_body<Pet30>("createPet", "application/json", zero_weight_req.root(), bindings);
  ASSERT_FALSE(req_zero.has_value());
  EXPECT_EQ(req_zero.diagnostics().first_error_code(), ErrorCode::numeric_exclusive_minimum);

  // Invalid request: readOnly `id` sent in request body.
  const auto readonly_req = make_document(Json::object({
      {"id", 7},
      {"name", "Milo"},
      {"weight", 4.5},
  }));
  const auto req_ro = api.decode_request_body<Pet30>("createPet", "application/json", readonly_req.root(), bindings);
  ASSERT_FALSE(req_ro.has_value());
  EXPECT_EQ(req_ro.diagnostics().first_error_code(), ErrorCode::object_read_only_property);

  // Valid response: readOnly `id` present, nullable `nickname` is null, `weight` is 4.5.
  const auto valid_resp = make_document(Json::object({
      {"id", 7},
      {"name", "Milo"},
      {"nickname", nullptr},
      {"weight", 4.5},
  }));
  const auto resp_ok =
      api.decode_response_body<Pet30>("createPet", 201, "application/json", valid_resp.root(), bindings);
  ASSERT_TRUE(resp_ok.has_value());
  ASSERT_TRUE(resp_ok.value().id.has_value());
  EXPECT_EQ(*resp_ok.value().id, 7);
  EXPECT_EQ(resp_ok.value().name, "Milo");
  EXPECT_FALSE(resp_ok.value().nickname.has_value());
  ASSERT_TRUE(resp_ok.value().weight.has_value());
  EXPECT_DOUBLE_EQ(*resp_ok.value().weight, 4.5);
}

TEST(OascppOpenApiDocument, strictly_rejects_invalid_openapi_3_0_documents) {
  // Missing `paths` -> missing_field.
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.0.3"},
        {"info", Json::object({{"title", "NoPaths"}, {"version", "1.0.0"}})},
        {"components", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::missing_field);
  }

  // Non-object `paths` -> invalid_type.
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.0.3"},
        {"info", Json::object({{"title", "BadPaths"}, {"version", "1.0.0"}})},
        {"paths", Json::array({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::invalid_type);
  }

  // Root `webhooks` -> unexpected_field.
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.0.3"},
        {"info", Json::object({{"title", "WithWebhooks"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
        {"webhooks", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::unexpected_field);
  }

  // Root `jsonSchemaDialect` -> unexpected_field.
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.0.3"},
        {"jsonSchemaDialect", "https://json-schema.org/draft/2020-12/schema"},
        {"info", Json::object({{"title", "WithDialect"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::unexpected_field);
  }

  // `components.pathItems` -> unexpected_field.
  {
    auto doc = make_document(Json::object({
        {"openapi", "3.0.3"},
        {"info", Json::object({{"title", "WithPathItems"}, {"version", "1.0.0"}})},
        {"components", Json::object({{"pathItems", Json::object({})}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, ErrorCode::unexpected_field);
  }

  // Malformed "3.0." and "3.0.abc" -> invalid_value.
  for (const char* bad_ver : {"3.0.", "3.0.abc"}) {
    auto doc = make_document(Json::object({
        {"openapi", bad_ver},
        {"info", Json::object({{"title", "BadVer30"}, {"version", "1.0.0"}})},
        {"paths", Json::object({})},
    }));
    const auto res = oa::Document::compile(std::move(doc));
    ASSERT_FALSE(res.has_value()) << bad_ver;
    EXPECT_EQ(res.error().code, ErrorCode::invalid_value) << bad_ver;
  }
}

}  // namespace
