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

TEST(OascppOpenApiDocument, rejects_openapi_3_0_with_unsupported_dialect) {
  auto doc = make_document(Json::object({
      {"openapi", "3.0.3"},
      {"info", Json::object({{"title", "Old"}, {"version", "1.0"}})},
      {"paths", Json::object({})},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, ErrorCode::unsupported_dialect);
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

}  // namespace
