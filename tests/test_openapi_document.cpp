#include <gtest/gtest.h>

#include <memory>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/presets.hpp>
#include <string>

#include "json_dsl.hpp"

namespace {

namespace oa = oascpp::openapi;
namespace js = oascpp::schema;
using oascpp::CoreError;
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
                {"Pet", Json::object({
                            {"type", "object"},
                            {"properties", Json::object({
                                               {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                                               {"name", Json::object({{"type", "string"}, {"minLength", 1}})},
                                               {"secret", Json::object({{"type", "string"}, {"writeOnly", true}})},
                                           })},
                            {"required", Json::array({"name"})},
                        })},
                {"Error", Json::object({
                              {"type", "object"},
                              {"properties", Json::object({
                                                 {"code", Json::object({{"type", "integer"}})},
                                                 {"message", Json::object({{"type", "string"}})},
                                             })},
                              {"required", Json::array({"code", "message"})},
                          })},
            })},
           {"parameters", Json::object({
                              {"TraceHeader", Json::object({
                                                  {"name", "X-Trace-Id"},
                                                  {"in", "header"},
                                                  {"required", false},
                                                  {"schema", Json::object({{"type", "string"}})},
                                              })},
                          })},
           {"requestBodies",
            Json::object({
                {"PetBody", Json::object({
                                {"description", "Pet to create"},
                                {"required", true},
                                {"content", Json::object({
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
                          {"application/json", Json::object({
                                                   {"schema", Json::object({{"$ref", "#/components/schemas/Error"}})},
                                               })},
                      })},
                 })},
                {"DefaultError",
                 Json::object({
                     {"description", "Unexpected error"},
                     {"content",
                      Json::object({
                          {"application/json", Json::object({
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
                {"parameters", Json::array({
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
                                         {"schema", Json::object({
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
                               {"content", Json::object({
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
  const auto create_op_id = doc.operation("createPet");
  ASSERT_TRUE(create_op_id.has_value());
  EXPECT_EQ(create_op_id->model().operation_id, "createPet");
  const auto create_op_route = doc.operation("POST", "/pets");
  ASSERT_TRUE(create_op_route.has_value());

  const auto req_target_id = create_op_id->request_body("application/json; charset=utf-8");
  ASSERT_TRUE(req_target_id.has_value());
  const auto req_target_route = create_op_route->request_body("APPLICATION/JSON; charset=utf-8");
  ASSERT_TRUE(req_target_route.has_value());

  const auto valid_req = make_document(Json::object({{"name", "Fido"}, {"secret", "top"}}));
  EXPECT_TRUE(req_target_id->validate(valid_req.root()).ok());
  EXPECT_TRUE(req_target_route->validate(valid_req.root()).ok());

  // Request body validation: AccessMode::request rejects readOnly property.
  const auto readonly_req = make_document(Json::object({{"id", 1}, {"name", "Fido"}}));
  const auto req_res = req_target_id->validate(readonly_req.root());
  EXPECT_FALSE(req_res.ok());
  EXPECT_EQ(req_res.first_error_code(), oascpp::schema::SchemaError::object_read_only_property);

  // Response body validation: accepts readOnly on exact status 201.
  const auto resp_201_id = create_op_id->response(201, "application/json");
  ASSERT_TRUE(resp_201_id.has_value());
  const auto create_op_lower = doc.operation("post", "/pets");
  ASSERT_TRUE(create_op_lower.has_value());
  const auto resp_201_route = create_op_lower->response(201, "application/json; charset=utf-8");
  ASSERT_TRUE(resp_201_route.has_value());

  const auto valid_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}}));
  EXPECT_TRUE(resp_201_id->validate(valid_resp.root()).ok());
  EXPECT_TRUE(resp_201_route->validate(valid_resp.root()).ok());

  // Response body validation: AccessMode::response rejects writeOnly property.
  const auto writeonly_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}, {"secret", "leak"}}));
  const auto resp_res = resp_201_id->validate(writeonly_resp.root());
  EXPECT_FALSE(resp_res.ok());
  EXPECT_EQ(resp_res.first_error_code(), oascpp::schema::SchemaError::object_write_only_property);

  // Response status matching: 404 -> 4XX, 500 -> default.
  const auto resp_404 = create_op_id->response(404, "application/json");
  ASSERT_TRUE(resp_404.has_value());
  const auto resp_500 = create_op_id->response(500, "application/json");
  ASSERT_TRUE(resp_500.has_value());

  const auto err_body = make_document(Json::object({{"code", 404}, {"message", "not found"}}));
  EXPECT_TRUE(resp_404->validate(err_body.root()).ok());
  EXPECT_TRUE(resp_500->validate(err_body.root()).ok());

  const auto bad_err_body = make_document(Json::object({{"code", "not-an-int"}}));
  EXPECT_FALSE(resp_404->validate(bad_err_body.root()).ok());

  // Lookup and routing error codes returned directly via Result.
  const auto missing_op = doc.operation("noSuchOp");
  ASSERT_FALSE(missing_op.has_value());
  EXPECT_EQ(missing_op.error().code, oascpp::openapi::OpenApiError::route_not_found);

  const auto list_op_view = doc.operation("listPets");
  ASSERT_TRUE(list_op_view.has_value());
  const auto no_body_op = list_op_view->request_body("application/json");
  ASSERT_FALSE(no_body_op.has_value());
  EXPECT_EQ(no_body_op.error().code, oascpp::openapi::OpenApiError::request_body_missing);

  const auto bad_mt = create_op_id->request_body("text/plain");
  ASSERT_FALSE(bad_mt.has_value());
  EXPECT_EQ(bad_mt.error().code, oascpp::openapi::OpenApiError::media_type_unsupported);

  const auto unmatched_status = list_op_view->response(404, "application/json");
  ASSERT_FALSE(unmatched_status.has_value());
  EXPECT_EQ(unmatched_status.error().code, oascpp::openapi::OpenApiError::response_status_unmatched);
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
    EXPECT_EQ(res.error().code, oascpp::schema::SchemaError::unsupported_dialect) << unsupported_ver;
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
  EXPECT_EQ(res.error().code, CoreError::missing_field);
}

TEST(OascppOpenApiDocument, rejects_path_not_starting_with_slash) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "BadPath"}, {"version", "1.0"}})},
      {"paths", Json::object({{"pets", Json::object({})}})},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, CoreError::invalid_value);
}

TEST(OascppOpenApiDocument, rejects_duplicate_operation_id) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "DupOp"}, {"version", "1.0"}})},
      {"paths", Json::object({
                    {"/a", Json::object({{"get", Json::object({{"operationId", "sameOp"}})}})},
                    {"/b", Json::object({{"post", Json::object({{"operationId", "sameOp"}})}})},
                })},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, CoreError::invalid_value);
}

TEST(OascppOpenApiDocument, rejects_circular_openapi_ref) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Cycle"}, {"version", "1.0"}})},
      {"components", Json::object({
                         {"requestBodies", Json::object({
                                               {"A", Json::object({{"$ref", "#/components/requestBodies/B"}})},
                                               {"B", Json::object({{"$ref", "#/components/requestBodies/A"}})},
                                           })},
                     })},
      {"paths",
       Json::object({
           {"/cycle", Json::object({
                          {"post", Json::object({
                                       {"operationId", "cycleOp"},
                                       {"requestBody", Json::object({{"$ref", "#/components/requestBodies/A"}})},
                                   })},
                      })},
       })},
  }));
  const auto res = oa::Document::compile(std::move(doc));
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, CoreError::circular_reference);
}

TEST(OascppOpenApiDocument, resolves_external_ref_via_schema_registry) {
  auto external = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"components",
       Json::object({
           {"schemas", Json::object({
                           {"Widget", Json::object({
                                          {"type", "object"},
                                          {"properties", Json::object({{"sku", Json::object({{"type", "string"},
                                                                                             {"minLength", 3}})}})},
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
                          {"application/json", Json::object({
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
                          {"201", Json::object({
                                      {"description", "Created"},
                                      {"content", Json::object({
                                                      {"application/json",
                                                       Json::object({
                                                           {"schema", Json::object({{"$ref",
                                                                                     "https://example.com/common.json#/"
                                                                                     "components/schemas/Widget"}})},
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

  const auto widget_op = doc.operation("createWidget");
  ASSERT_TRUE(widget_op.has_value());
  const auto widget_req = widget_op->request_body("application/json");
  ASSERT_TRUE(widget_req.has_value());
  const auto widget_resp = widget_op->response(201, "application/json");
  ASSERT_TRUE(widget_resp.has_value());

  const auto ok_widget = make_document(Json::object({{"sku", "ABC-123"}}));
  const auto bad_widget = make_document(Json::object({{"sku", "A"}}));
  EXPECT_TRUE(widget_req->validate(ok_widget.root()).ok());
  EXPECT_FALSE(widget_req->validate(bad_widget.root()).ok());
  EXPECT_TRUE(widget_resp->validate(ok_widget.root()).ok());
  EXPECT_FALSE(widget_resp->validate(bad_widget.root()).ok());
}

TEST(OascppOpenApiDocument, compiles_valid_document_with_zero_schemas) {
  auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "HealthOnly"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/health",
            Json::object({
                {"get", Json::object({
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
  EXPECT_EQ(res_unsupported.error().code, oascpp::schema::SchemaError::unsupported_dialect);

  auto doc_non_string = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"jsonSchemaDialect", 42},
      {"info", Json::object({{"title", "BadDialectType"}, {"version", "1.0.0"}})},
      {"paths", Json::object({})},
  }));
  const auto res_non_string = oa::Document::compile(std::move(doc_non_string));
  ASSERT_FALSE(res_non_string.has_value());
  EXPECT_EQ(res_non_string.error().code, CoreError::invalid_type);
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
                                                        {"properties",
                                                         Json::object({{"ok", Json::object({{"type", "boolean"}})}})},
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
    return oascpp::Error{oascpp::schema::SchemaError::unresolved_reference, "not found"};
  };

  auto root = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "LoaderTest"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/ping", Json::object({
                         {"get", Json::object({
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

  const auto ping_resp = compiled.value().operation("ping")->response(200, "application/json");
  ASSERT_TRUE(ping_resp.has_value());
  const auto ok_body = make_document(Json::object({{"ok", true}}));
  const auto bad_body = make_document(Json::object({{"ok", "yes"}}));
  EXPECT_TRUE(ping_resp->validate(ok_body.root()).ok());
  EXPECT_FALSE(ping_resp->validate(bad_body.root()).ok());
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
                                              {"schema", Json::object({{"type", "array"},
                                                                       {"items", Json::object({{"type", "string"}})}})},
                                          })},
                                     })},
                                })},
                           })},
                      })},
                 })},
            })},
       })},
      {"paths", Json::object({
                    {"/items", Json::object({{"$ref", "#/components/pathItems/ItemsPath"}})},
                })},
  }));

  const auto compiled = oa::Document::compile(std::move(doc));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::PathItem* path = compiled.value().find_path("/items");
  ASSERT_NE(path, nullptr);
  EXPECT_EQ(path->summary, "Items resource");
  ASSERT_NE(compiled.value().find_operation("getItems"), nullptr);
  const auto items_resp = compiled.value().operation("GET", "/items")->response(200, "application/json");
  ASSERT_TRUE(items_resp.has_value());
  EXPECT_TRUE(items_resp->validate(make_document(Json::array({"a", "b"})).root()).ok());
  EXPECT_FALSE(items_resp->validate(make_document(Json::array({1})).root()).ok());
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
    EXPECT_EQ(res.error().code, CoreError::invalid_value) << bad_ver;
  }

  auto missing_ver = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "NoVersion"}})},
      {"paths", Json::object({})},
  }));
  const auto res_missing_ver = oa::Document::compile(std::move(missing_ver));
  ASSERT_FALSE(res_missing_ver.has_value());
  EXPECT_EQ(res_missing_ver.error().code, CoreError::missing_field);

  auto bad_webhooks = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "BadWebhooks"}, {"version", "1.0"}})},
      {"webhooks", Json::array({})},
  }));
  const auto res_webhooks = oa::Document::compile(std::move(bad_webhooks));
  ASSERT_FALSE(res_webhooks.has_value());
  EXPECT_EQ(res_webhooks.error().code, CoreError::invalid_type);
}

TEST(OascppOpenApiDocument, source_view_works_for_zero_schema_external_ref) {
  auto external = std::make_shared<const oascpp::ParsedDocument>(make_document(Json::object({
      {"components",
       Json::object({
           {"pathItems",
            Json::object({
                {"HealthPath", Json::object({
                                   {"get", Json::object({
                                               {"operationId", "extHealth"},
                                               {"x-owner", "platform"},
                                               {"responses", Json::object({
                                                                 {"204", Json::object({{"description", "No Content"},
                                                                                       {"x-tag", "ok"}})},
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
                {"Pet", Json::object({
                            {"type", "object"},
                            {"properties", Json::object({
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
                          {"content", Json::object({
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
                               {"content", Json::object({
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

  const auto create_op_id = doc.operation("createPet");
  ASSERT_TRUE(create_op_id.has_value());
  const auto req_target_id = create_op_id->request_body("application/json; charset=utf-8");
  ASSERT_TRUE(req_target_id.has_value());

  const auto by_id = req_target_id->decode<PetDto>(valid_req.root(), bindings);
  ASSERT_TRUE(by_id.has_value());
  EXPECT_FALSE(by_id.value().id.has_value());
  EXPECT_EQ(by_id.value().name, "Fido");
  EXPECT_EQ(by_id.value().status, "available");
  ASSERT_TRUE(by_id.value().secret.has_value());
  EXPECT_EQ(*by_id.value().secret, "top-secret");

  const auto create_op_route = doc.operation("POST", "/pets");
  ASSERT_TRUE(create_op_route.has_value());
  const auto req_target_route = create_op_route->request_body("application/json");
  ASSERT_TRUE(req_target_route.has_value());

  const auto by_route = req_target_route->decode<PetDto>(valid_req.root(), bindings);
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
  const auto short_res = req_target_id->decode<PetWithTrackedName>(short_name_req.root(), tracked_bindings);
  ASSERT_FALSE(short_res.has_value());
  EXPECT_EQ(decoder_calls, 0);
  ASSERT_NE(short_res.diagnostics().first_error(), nullptr);
  EXPECT_EQ(short_res.diagnostics().first_error_code(), oascpp::schema::SchemaError::string_min_length);
  EXPECT_EQ(short_res.diagnostics().first_error()->instance_path.to_string(), "/name");
  EXPECT_EQ(short_res.diagnostics().first_error()->schema_path.to_string(),
            "/components/schemas/Pet/properties/name/minLength");

  // Schema violation: readOnly property rejected under default AccessMode::request.
  const auto readonly_req = make_document(Json::object({{"id", 7}, {"name", "Fido"}}));
  const auto ro_res = req_target_route->decode<PetDto>(readonly_req.root(), bindings);
  ASSERT_FALSE(ro_res.has_value());
  ASSERT_NE(ro_res.diagnostics().first_error(), nullptr);
  EXPECT_EQ(ro_res.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_read_only_property);
  EXPECT_EQ(ro_res.diagnostics().first_error()->instance_path.to_string(), "/id");
  EXPECT_EQ(ro_res.diagnostics().first_error()->schema_path.to_string(),
            "/components/schemas/Pet/properties/id/readOnly");

  // Unknown operation -> route_not_found.
  const auto unknown_op = doc.operation("missingOp");
  ASSERT_FALSE(unknown_op.has_value());
  EXPECT_EQ(unknown_op.error().code, oascpp::openapi::OpenApiError::route_not_found);

  // Unsupported media type -> media_type_unsupported.
  const auto bad_mt = create_op_id->request_body("text/plain");
  ASSERT_FALSE(bad_mt.has_value());
  EXPECT_EQ(bad_mt.error().code, oascpp::openapi::OpenApiError::media_type_unsupported);
}

TEST(OascppOpenApiDocument, decode_response_body_validates_and_decodes) {
  auto compiled = oa::Document::compile(make_petstore_with_defaults_doc());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, PetDto, oascpp::field("id", &PetDto::id), oascpp::field("name", &PetDto::name),
                          oascpp::field("status", &PetDto::status), oascpp::field("secret", &PetDto::secret))
                  .has_value());

  const auto resp_target_id = doc.operation("createPet")->response(201, "application/json");
  ASSERT_TRUE(resp_target_id.has_value());
  const auto resp_target_route = doc.operation("post", "/pets")->response(201, "application/json; charset=utf-8");
  ASSERT_TRUE(resp_target_route.has_value());

  const auto valid_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}}));
  const auto by_id = resp_target_id->decode<PetDto>(valid_resp.root(), bindings);
  ASSERT_TRUE(by_id.has_value());
  ASSERT_TRUE(by_id.value().id.has_value());
  EXPECT_EQ(*by_id.value().id, 42);
  EXPECT_EQ(by_id.value().name, "Fido");
  EXPECT_EQ(by_id.value().status, "available");
  EXPECT_FALSE(by_id.value().secret.has_value());

  const auto by_route = resp_target_route->decode<PetDto>(valid_resp.root(), bindings);
  ASSERT_TRUE(by_route.has_value());
  ASSERT_TRUE(by_route.value().id.has_value());
  EXPECT_EQ(*by_route.value().id, 42);
  EXPECT_EQ(by_route.value().name, "Fido");
  EXPECT_EQ(by_route.value().status, "available");

  // writeOnly property rejected under default AccessMode::response.
  const auto writeonly_resp = make_document(Json::object({{"id", 42}, {"name", "Fido"}, {"secret", "leak"}}));
  const auto wo_res = resp_target_id->decode<PetDto>(writeonly_resp.root(), bindings);
  ASSERT_FALSE(wo_res.has_value());
  ASSERT_NE(wo_res.diagnostics().first_error(), nullptr);
  EXPECT_EQ(wo_res.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_write_only_property);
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

  const auto pet_target = doc.schema_target("Pet");
  ASSERT_TRUE(pet_target.has_value());

  const auto pet = make_document(Json::object({{"id", 9}, {"name", "Rex"}, {"status", "adopted"}}));
  const auto decoded = pet_target->decode<PetDto>(pet.root(), bindings);
  ASSERT_TRUE(decoded.has_value());
  ASSERT_TRUE(decoded.value().id.has_value());
  EXPECT_EQ(*decoded.value().id, 9);
  EXPECT_EQ(decoded.value().name, "Rex");
  EXPECT_EQ(decoded.value().status, "adopted");

  const auto missing = doc.schema_target("NoSuchSchema");
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().code, oascpp::schema::SchemaError::schema_invalid);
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
                          {"content", Json::object({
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
                               {"content", Json::object({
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

  const auto create_op = api.operation("createPet");
  ASSERT_TRUE(create_op.has_value());
  const auto create_req = create_op->request_body("application/json");
  ASSERT_TRUE(create_req.has_value());
  const auto create_resp = create_op->response(201, "application/json");
  ASSERT_TRUE(create_resp.has_value());

  // Valid request: readOnly `id` omitted despite being in `required`, nullable `nickname` is null, `weight` > 0.
  const auto valid_req = make_document(Json::object({
      {"name", "Milo"},
      {"nickname", nullptr},
      {"weight", 4.5},
  }));
  const auto req_ok = create_req->decode<Pet30>(valid_req.root(), bindings);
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
  const auto req_zero = create_req->decode<Pet30>(zero_weight_req.root(), bindings);
  ASSERT_FALSE(req_zero.has_value());
  EXPECT_EQ(req_zero.diagnostics().first_error_code(), oascpp::schema::SchemaError::numeric_exclusive_minimum);

  // Invalid request: readOnly `id` sent in request body.
  const auto readonly_req = make_document(Json::object({
      {"id", 7},
      {"name", "Milo"},
      {"weight", 4.5},
  }));
  const auto req_ro = create_req->decode<Pet30>(readonly_req.root(), bindings);
  ASSERT_FALSE(req_ro.has_value());
  EXPECT_EQ(req_ro.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_read_only_property);

  // Valid response: readOnly `id` present, nullable `nickname` is null, `weight` is 4.5.
  const auto valid_resp = make_document(Json::object({
      {"id", 7},
      {"name", "Milo"},
      {"nickname", nullptr},
      {"weight", 4.5},
  }));
  const auto resp_ok = create_resp->decode<Pet30>(valid_resp.root(), bindings);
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
    EXPECT_EQ(res.error().code, CoreError::missing_field);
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
    EXPECT_EQ(res.error().code, CoreError::invalid_type);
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
    EXPECT_EQ(res.error().code, CoreError::unexpected_field);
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
    EXPECT_EQ(res.error().code, CoreError::unexpected_field);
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
    EXPECT_EQ(res.error().code, CoreError::unexpected_field);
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
    EXPECT_EQ(res.error().code, CoreError::invalid_value) << bad_ver;
  }
}

TEST(OascppOpenApiDocument, target_resolution_errors_are_returned_as_result_errors) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Errors"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/no-schema",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "postNoSchema"},
                     {"requestBody", Json::object({
                                         {"content", Json::object({{"application/json", Json::object({})}})},
                                     })},
                     {"responses", Json::object({
                                       {"200", Json::object({
                                                   {"description", "Empty media type"},
                                                   {"content", Json::object({{"application/json", Json::object({})}})},
                                               })},
                                   })},
                 })},
            })},
           {"/no-body",
            Json::object({
                {"get", Json::object({
                            {"operationId", "getOnly"},
                            {"responses", Json::object({{"204", Json::object({{"description", "No content"}})}})},
                        })},
            })},
       })},
  }));

  auto compiled = oa::Document::compile(std::move(spec));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  // route_not_found (both by operationId and by method+path)
  const auto missing_by_id = doc.operation("unknownOp");
  ASSERT_FALSE(missing_by_id.has_value());
  EXPECT_EQ(missing_by_id.error().code, oascpp::openapi::OpenApiError::route_not_found);

  const auto missing_by_route = doc.operation("DELETE", "/no-body");
  ASSERT_FALSE(missing_by_route.has_value());
  EXPECT_EQ(missing_by_route.error().code, oascpp::openapi::OpenApiError::route_not_found);

  // schema_invalid on missing component schema
  const auto missing_schema = doc.schema_target("MissingSchema");
  ASSERT_FALSE(missing_schema.has_value());
  EXPECT_EQ(missing_schema.error().code, oascpp::schema::SchemaError::schema_invalid);

  // request_body_missing
  const auto get_op = doc.operation("getOnly");
  ASSERT_TRUE(get_op.has_value());
  const auto missing_body = get_op->request_body();
  ASSERT_FALSE(missing_body.has_value());
  EXPECT_EQ(missing_body.error().code, oascpp::openapi::OpenApiError::request_body_missing);

  // response_status_unmatched
  const auto unmatched_status = get_op->response(404);
  ASSERT_FALSE(unmatched_status.has_value());
  EXPECT_EQ(unmatched_status.error().code, oascpp::openapi::OpenApiError::response_status_unmatched);

  // media_type_unsupported
  const auto post_op = doc.operation("postNoSchema");
  ASSERT_TRUE(post_op.has_value());
  const auto bad_req_mt = post_op->request_body("text/plain");
  ASSERT_FALSE(bad_req_mt.has_value());
  EXPECT_EQ(bad_req_mt.error().code, oascpp::openapi::OpenApiError::media_type_unsupported);

  const auto bad_resp_mt = post_op->response(200, "text/plain");
  ASSERT_FALSE(bad_resp_mt.has_value());
  EXPECT_EQ(bad_resp_mt.error().code, oascpp::openapi::OpenApiError::media_type_unsupported);

  // schema_invalid when media type has no schema
  const auto no_req_schema = post_op->request_body("application/json");
  ASSERT_FALSE(no_req_schema.has_value());
  EXPECT_EQ(no_req_schema.error().code, oascpp::schema::SchemaError::schema_invalid);

  const auto no_resp_schema = post_op->response(200, "application/json");
  ASSERT_FALSE(no_resp_schema.has_value());
  EXPECT_EQ(no_resp_schema.error().code, oascpp::schema::SchemaError::schema_invalid);

  // Default-constructed Target is invalid and reports schema_invalid cleanly.
  const oa::Target empty_target;
  EXPECT_FALSE(empty_target.valid());
  const auto empty_vr = empty_target.validate(make_document(Json::object({})).root());
  EXPECT_FALSE(empty_vr.ok());
  EXPECT_EQ(empty_vr.first_error_code(), oascpp::schema::SchemaError::schema_invalid);
}

struct StrictUserDto {
  std::string email;
  std::string code;
};

TEST(OascppOpenApiDocument, document_default_validation_options_inherited_and_overridable) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "StrictAPI"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"User", Json::object({
                             {"type", "object"},
                             {"properties", Json::object({
                                                {"email", Json::object({{"type", "string"}, {"format", "email"}})},
                                                {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}$"}})},
                                            })},
                             {"required", Json::array({"email", "code"})},
                         })},
            })},
       })},
      {"paths",
       Json::object({
           {"/users",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "createUser"},
                     {"requestBody",
                      Json::object({
                          {"required", true},
                          {"content",
                           Json::object({
                               {"application/json",
                                Json::object({{"schema", Json::object({{"$ref", "#/components/schemas/User"}})}})},
                           })},
                      })},
                     {"responses", Json::object({{"201", Json::object({{"description", "Created"}})}})},
                 })},
            })},
       })},
  }));

  oa::CompileOptions opts;
  opts.validation_options = js::make_strict_validation_options();
  auto compiled = oa::Document::compile(std::move(spec), std::move(opts));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  EXPECT_EQ(doc.default_validation_options(js::AccessMode::none).access_mode, js::AccessMode::none);
  EXPECT_EQ(doc.default_validation_options(js::AccessMode::request).access_mode, js::AccessMode::request);
  EXPECT_EQ(doc.default_validation_options(js::AccessMode::response).access_mode, js::AccessMode::response);
  EXPECT_TRUE(doc.default_validation_options(js::AccessMode::request).format_assertion);

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, StrictUserDto, oascpp::field("email", &StrictUserDto::email),
                          oascpp::field("code", &StrictUserDto::code))
                  .has_value());

  const auto target = doc.operation("createUser")->request_body();
  ASSERT_TRUE(target.has_value());
  EXPECT_TRUE(target->valid());
  EXPECT_EQ(target->default_access_mode(), js::AccessMode::request);

  // Reuse the same resolved Target across multiple instances.
  const auto valid_user = make_document(Json::object({{"email", "ada@example.com"}, {"code", "ABC"}}));
  const auto bad_email = make_document(Json::object({{"email", "not-an-email"}, {"code", "ABC"}}));
  const auto bad_pattern = make_document(Json::object({{"email", "ada@example.com"}, {"code", "abc"}}));

  EXPECT_TRUE(target->validate(valid_user.root()).ok());
  const auto dec_ok = target->decode<StrictUserDto>(valid_user.root(), bindings);
  ASSERT_TRUE(dec_ok.has_value());
  EXPECT_EQ(dec_ok.value().email, "ada@example.com");
  EXPECT_EQ(dec_ok.value().code, "ABC");

  // Strict document defaults catch invalid email format and regex pattern.
  const auto vr_email = target->validate(bad_email.root());
  EXPECT_FALSE(vr_email.ok());
  EXPECT_EQ(vr_email.first_error_code(), oascpp::schema::SchemaError::string_format);

  const auto dec_email = target->decode<StrictUserDto>(bad_email.root(), bindings);
  ASSERT_FALSE(dec_email.has_value());
  EXPECT_EQ(dec_email.diagnostics().first_error_code(), oascpp::schema::SchemaError::string_format);

  const auto vr_pattern = target->validate(bad_pattern.root());
  EXPECT_FALSE(vr_pattern.ok());
  EXPECT_EQ(vr_pattern.first_error_code(), oascpp::schema::SchemaError::string_pattern);

  // Per-call ValidationOptions overrides document defaults (e.g., disabling format_assertion).
  js::ValidationOptions relaxed = js::make_strict_validation_options();
  relaxed.format_assertion = false;
  EXPECT_TRUE(target->validate(bad_email.root(), relaxed).ok());
  const auto dec_relaxed = target->decode<StrictUserDto>(bad_email.root(), bindings, relaxed);
  ASSERT_TRUE(dec_relaxed.has_value());
  EXPECT_EQ(dec_relaxed.value().email, "not-an-email");
}

TEST(OascppOpenApiDocument, document_default_decode_options_inherited_by_target_decode) {
  oa::CompileOptions opts;
  opts.decode_options.apply_defaults = false;
  auto compiled = oa::Document::compile(make_petstore_with_defaults_doc(), std::move(opts));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();
  EXPECT_FALSE(doc.default_decode_options().apply_defaults);

  oascpp::Bindings bindings;
  ASSERT_TRUE(OASCPP_BIND(bindings, PetDto, oascpp::field("id", &PetDto::id), oascpp::field("name", &PetDto::name),
                          oascpp::field("status", &PetDto::status), oascpp::field("secret", &PetDto::secret))
                  .has_value());

  const auto target = doc.operation("createPet")->request_body();
  ASSERT_TRUE(target.has_value());

  // `status` is omitted from the payload; with apply_defaults=false, decode fails with missing_field
  // because PetDto::status is a required (non-optional) std::string and no schema default is applied.
  const auto omitted_status = make_document(Json::object({{"name", "Fido"}}));
  const auto res = target->decode<PetDto>(omitted_status.root(), bindings);
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.diagnostics().first_error_code(), CoreError::missing_field);

  // Explicit per-call DecodeOptions{apply_defaults=true} overrides the document default.
  oascpp::DecodeOptions with_defaults;
  with_defaults.apply_defaults = true;
  const auto res_override =
      target->decode<PetDto>(omitted_status.root(), bindings, js::ValidationOptions{}, with_defaults);
  ASSERT_TRUE(res_override.has_value());
  EXPECT_EQ(res_override.value().name, "Fido");
  EXPECT_EQ(res_override.value().status, "available");
}

TEST(OascppOpenApiDocument, concrete_paths_take_priority_and_templates_match_request_paths) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Routing"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/pets/mine", Json::object({
                              {"get", Json::object({
                                          {"operationId", "concretePet"},
                                          {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                                      })},
                          })},
           {"/pets/{petId}",
            Json::object({
                {"get", Json::object({
                            {"operationId", "templatePet"},
                            {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                        })},
            })},
           {"/orgs/{orgId}/pets/{petId}",
            Json::object({
                {"get", Json::object({
                            {"operationId", "nestedPet"},
                            {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                        })},
            })},
       })},
  }));

  auto compiled = oa::Document::compile(std::move(spec));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oa::Document& doc = compiled.value();

  const oa::Operation* concrete = doc.find_operation_by_path("GET", "/pets/mine");
  ASSERT_NE(concrete, nullptr);
  EXPECT_EQ(concrete->operation_id, "concretePet");

  const oa::Operation* templated = doc.find_operation_by_path("get", "/pets/123?expand=true");
  ASSERT_NE(templated, nullptr);
  EXPECT_EQ(templated->operation_id, "templatePet");

  const oa::Operation* nested = doc.find_operation_by_path("GET", "/orgs/acme/pets/42");
  ASSERT_NE(nested, nullptr);
  EXPECT_EQ(nested->operation_id, "nestedPet");

  EXPECT_EQ(doc.find_operation_by_path("POST", "/pets/mine"), nullptr);
  EXPECT_EQ(doc.find_operation_by_path("GET", "/pets/"), nullptr);

  const auto view = doc.operation_by_path("GET", "/pets/123");
  ASSERT_TRUE(view.has_value());
  EXPECT_EQ(view->model().operation_id, "templatePet");
  const auto missing = doc.operation_by_path("DELETE", "/pets/123");
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().code, oascpp::openapi::OpenApiError::route_not_found);
}

}  // namespace
