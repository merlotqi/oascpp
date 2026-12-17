/**
 * @file test_audit_edge_cases.cpp
 * @brief Diagnostic edge-case test suite covering the 3 core pipeline goals:
 *   1. OpenAPI JSON/YAML specification parsing & AST lowering (3.0 / 3.1 / 3.2)
 *   2. User JSON payload validation, ECMA-262 regex/format checking & error diagnostics
 *   3. Post-validation C++ struct decoding & binding consistency
 *
 * Each test asserts the SPEC-CORRECT / EXPECTED behavior so failing assertions
 * directly surface real bugs and turn green as fixes land.
 * (Process-crashing stack-overflow / OOM bombs are documented in comments rather
 * than executed unguarded.)
 */

#include <gtest/gtest.h>

#include <cstdint>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/adapters/yaml_cpp.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/document_builder.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/regex/ecma_262.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
namespace oas = oascpp::openapi;
using oascpp::ValidationStatus;
using oascpp_test::Json;
using oascpp_test::make_document;

// ============================================================================
// PILLAR 1: OpenAPI JSON/YAML Reading, Core Value Model & AST Lowering
// ============================================================================

TEST(AuditPillar1OpenApi, root_dollar_schema_on_openapi_document_compiles) {
  // Real-world OpenAPI 3.1 files routinely carry a root `$schema` pointing to
  // the OpenAPI document meta-schema for IDE validation.
  auto spec = make_document(Json::object({
      {"$schema", "https://spec.openapis.org/oas/3.1/schema/2022-10-07"},
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Pets"}, {"version", "1.0.0"}})},
      {"components", Json::object({{"schemas", Json::object({
                                                   {"Pet", Json::object({{"type", "string"}})},
                                               })}})},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  EXPECT_TRUE(doc.has_value()) << (doc ? "" : doc.error().message);
}

TEST(AuditPillar1OpenApi, specification_extensions_in_paths_and_responses_are_allowed) {
  // OpenAPI 3.0/3.1/3.2 allow `x-*` extensions on Paths Object and Responses Object.
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Ext"}, {"version", "1.0.0"}})},
      {"paths", Json::object({
                    {"x-codegen-root", "/v1"},
                    {"/pets", Json::object({
                                  {"get", Json::object({
                                              {"operationId", "listPets"},
                                              {"responses", Json::object({
                                                                {"200", Json::object({{"description", "ok"}})},
                                                                {"x-cache-ttl", 60},
                                                            })},
                                          })},
                              })},
                })},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  EXPECT_TRUE(doc.has_value()) << (doc ? "" : doc.error().message);
}

TEST(AuditPillar1OpenApi, intra_segment_path_template_routes_concrete_request_path) {
  // Custom action paths like `/orders/{id}:cancel` or `/files/{name}.json` are
  // valid OpenAPI path templates.
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Orders"}, {"version", "1.0.0"}})},
      {"paths", Json::object({
                    {"/orders/{id}:cancel",
                     Json::object({
                         {"post", Json::object({
                                      {"operationId", "cancelOrder"},
                                      {"parameters", Json::array({Json::object({
                                                         {"name", "id"},
                                                         {"in", "path"},
                                                         {"required", true},
                                                         {"schema", Json::object({{"type", "string"}})},
                                                     })})},
                                      {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                                  })},
                     })},
                })},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  ASSERT_TRUE(doc.has_value());
  const auto op = doc->operation_by_path("POST", "/orders/42:cancel");
  EXPECT_TRUE(op.has_value()) << (op ? "" : op.error().message);
}

TEST(AuditPillar1OpenApi, media_type_wildcard_range_matches_specific_media_type) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Errors"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/items",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "getItems"},
                     {"responses",
                      Json::object({
                          {"500", Json::object({
                                      {"description", "error"},
                                      {"content", Json::object({
                                                      {"application/*",
                                                       Json::object({{"schema", Json::object({{"type", "object"}})}})},
                                                  })},
                                  })},
                      })},
                 })},
            })},
       })},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  ASSERT_TRUE(doc.has_value());
  const auto op = doc->operation("getItems");
  ASSERT_TRUE(op.has_value());
  const auto resp_target = op->response(500, "application/problem+json");
  EXPECT_TRUE(resp_target.has_value()) << (resp_target ? "" : resp_target.error().message);
}

TEST(AuditPillar1OpenApi, webhooks_operations_are_compiled_and_discoverable) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Hooks"}, {"version", "1.0.0"}})},
      {"webhooks",
       Json::object({
           {"petAdded",
            Json::object({
                {"post", Json::object({
                             {"operationId", "onPetAdded"},
                             {"requestBody",
                              Json::object({
                                  {"content", Json::object({
                                                  {"application/json",
                                                   Json::object({{"schema", Json::object({{"type", "object"}})}})},
                                              })},
                              })},
                             {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                         })},
            })},
           {"petRemoved",
            Json::object({
                {"delete", Json::object({
                               {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                           })},
            })},
       })},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  ASSERT_TRUE(doc.has_value());
  EXPECT_TRUE(doc->operation("onPetAdded").has_value());
  // Every compiled operation stays reachable by (method, path template) too,
  // including webhooks without an operationId; they are just not request paths.
  EXPECT_TRUE(doc->operation("POST", "petAdded").has_value());
  EXPECT_TRUE(doc->operation("DELETE", "petRemoved").has_value());
  EXPECT_FALSE(doc->operation_by_path("POST", "/petAdded").has_value());
}

TEST(AuditPillar1OpenApi, dot_segment_base_uri_resolves_same_document_ref) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Ref"}, {"version", "1.0.0"}})},
      {"components", Json::object({{"responses", Json::object({
                                                     {"Ok", Json::object({{"description", "ok"}})},
                                                 })}})},
      {"paths",
       Json::object({
           {"/p", Json::object({
                      {"get", Json::object({
                                  {"responses",
                                   Json::object({
                                       {"200", Json::object({{"$ref", "./openapi.json#/components/responses/Ok"}})},
                                   })},
                              })},
                  })},
       })},
  }));
  oas::CompileOptions opts;
  opts.base_uri = "./openapi.json";
  const auto doc = oas::Document::compile(std::move(spec), opts);
  EXPECT_TRUE(doc.has_value()) << (doc ? "" : doc.error().message);
}

TEST(AuditPillar1Core, document_builder_creation_order_preserves_documented_root) {
  // document_builder.hpp documents that the FIRST node created becomes the
  // document root, while later nodes may be built in any order before being
  // attached to their parent. The root handle is therefore node 0 by contract.
  oascpp::DocumentBuilder builder;
  const auto root = builder.make_object();
  const auto child = builder.make_string("hello");
  builder.append_member(root, "msg", child);
  const oascpp::ParsedDocument doc = builder.finish();

  EXPECT_TRUE(doc.root().is_object());
  EXPECT_TRUE(doc.root().find("msg").is_string());
}

TEST(AuditPillar1Core, deep_equal_is_symmetric_and_reflexive_on_duplicate_object_keys) {
  oascpp::DocumentBuilder b1;
  const auto r1 = b1.make_object();
  b1.append_member(r1, "x", b1.make_integer(1));
  b1.append_member(r1, "x", b1.make_integer(1));
  const auto doc_dup_same = b1.finish();

  oascpp::DocumentBuilder b2;
  const auto r2 = b2.make_object();
  b2.append_member(r2, "x", b2.make_integer(1));
  b2.append_member(r2, "y", b2.make_integer(999));
  const auto doc_other = b2.finish();

  EXPECT_EQ(oascpp::deep_equal(doc_dup_same.root(), doc_other.root()),
            oascpp::deep_equal(doc_other.root(), doc_dup_same.root()));
  EXPECT_FALSE(oascpp::deep_equal(doc_dup_same.root(), doc_other.root()));
}

#if OASCPP_HAS_YAML_CPP
TEST(AuditPillar1Yaml, explicit_yaml_str_tag_preserves_string_type) {
  constexpr std::string_view yaml_spec =
      "openapi: 3.1.0\n"
      "info:\n"
      "  title: Tagged API\n"
      "  version: !!str 1.0\n"
      "paths: {}\n";
  const auto doc = oascpp::adapters::yaml_cpp::load_openapi(yaml_spec);
  EXPECT_TRUE(doc.has_value()) << (doc ? "" : doc.error().message);
}
#endif

// ============================================================================
// PILLAR 2: ECMA-262 Regex Engine, Schema Validation, Formats & Diagnostics
// ============================================================================

TEST(AuditPillar2Regex, repeated_alternation_with_quantified_right_branch_matches) {
  const auto r1 = oascpp::regex::match_ecma_262("^(a|b+)+$", "aaa");
  const auto r2 = oascpp::regex::match_ecma_262("^(a|b+)+$", "aba");
  const auto r3 = oascpp::regex::match_ecma_262("^(a|b*)*$", "aa");
  EXPECT_EQ(r1, oascpp::regex::MatchResult::matched);
  EXPECT_EQ(r2, oascpp::regex::MatchResult::matched);
  EXPECT_EQ(r3, oascpp::regex::MatchResult::matched);
}

TEST(AuditPillar2Regex, quantifier_validation_and_literal_brace_following_quantifier) {
  // Literal `{` that is not a braced quantifier after `*` (Annex B grammar).
  EXPECT_EQ(oascpp::regex::match_ecma_262("^\\s*{", "  {"), oascpp::regex::MatchResult::matched);

  // Out-of-order quantifier bounds > 65535 and unclosed lookahead must be invalid.
  EXPECT_FALSE(oascpp::regex::is_valid_ecma_262("a{100000,70000}"));
  EXPECT_FALSE(oascpp::regex::is_valid_ecma_262("(?="));
  EXPECT_FALSE(oascpp::regex::is_valid_ecma_262("\\u{ZZZZ}"));
}

TEST(AuditPillar2Validator, unavailable_pattern_inside_not_and_oneof_reports_incomplete_not_invalid) {
  // Lookahead `^(?=a)a$` returns `unavailable` in the built-in linear engine.
  // Under `not`, an indeterminate subschema must yield `incomplete`, NEVER a
  // false `invalid` error claiming `"zzzz"` matched `^(?=a)a$`.
  const auto not_schema = js::Schema::compile(make_document(Json::object({
                                                  {"not", Json::object({{"type", "string"}, {"pattern", "^(?=a)a$"}})},
                                              })))
                              .value();
  const auto not_res = not_schema.validate(make_document(Json("zzzz")).root());
  EXPECT_EQ(not_res.status(), ValidationStatus::incomplete);
  EXPECT_TRUE(not_res.errors().empty());

  // Conversely, in `anyOf`, if another branch deterministically matches, the
  // overall instance is valid rather than tainted as `incomplete`.
  const auto any_schema = js::Schema::compile(make_document(Json::object({
                                                  {"anyOf", Json::array({
                                                                Json::object({{"pattern", "^(?=a)a$"}}),
                                                                Json::object({{"type", "string"}}),
                                                            })},
                                              })))
                              .value();
  const auto any_res = any_schema.validate(make_document(Json("hello")).root());
  EXPECT_EQ(any_res.status(), ValidationStatus::valid);
}

TEST(AuditPillar2Validator, additional_properties_false_emits_specific_schema_error_and_keyword) {
  const auto schema =
      js::Schema::compile(make_document(Json::object({
                              {"type", "object"},
                              {"properties", Json::object({{"a", Json::object({{"type", "integer"}})}})},
                              {"additionalProperties", false},
                          })))
          .value();
  const auto res = schema.validate(make_document(Json::object({{"a", 1}, {"extra", 2}})).root());
  ASSERT_FALSE(res.ok());
  EXPECT_EQ(res.first_error_code(), js::SchemaError::object_additional_property);
  ASSERT_NE(res.first_error(), nullptr);
  EXPECT_EQ(res.first_error()->keyword, "additionalProperties");
}

TEST(AuditPillar2Validator, readonly_property_wrapped_in_allof_is_exempt_from_request_required) {
  // Common OpenAPI 3.0/3.1 pattern: wrapping `$ref` in `allOf` to attach a
  // field description on a `readOnly` ID property that is `required` in responses.
  const auto schema =
      js::Schema::compile(
          make_document(Json::object({
              {"$defs", Json::object({
                            {"ReadOnlyId", Json::object({{"type", "string"}, {"readOnly", true}})},
                        })},
              {"type", "object"},
              {"required", Json::array({"id", "name"})},
              {"properties",
               Json::object({
                   {"id", Json::object({{"allOf", Json::array({Json::object({{"$ref", "#/$defs/ReadOnlyId"}})})}})},
                   {"name", Json::object({{"type", "string"}})},
               })},
          })))
          .value();
  js::ValidationOptions req_opts;
  req_opts.access_mode = js::AccessMode::request;

  const auto res = schema.validate(make_document(Json::object({{"name", "alice"}})).root(), req_opts);
  EXPECT_TRUE(res.ok()) << res.summary();
}

TEST(AuditPillar2Validator, diagnostic_paths_for_readonly_and_dependent_required_are_precise) {
  const auto ro_schema =
      js::Schema::compile(make_document(Json::object({
                              {"type", "object"},
                              {"properties", Json::object({
                                                 {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                                             })},
                          })))
          .value();
  js::ValidationOptions req_opts;
  req_opts.access_mode = js::AccessMode::request;
  const auto ro_res = ro_schema.validate(make_document(Json::object({{"id", 1}})).root(), req_opts);
  ASSERT_NE(ro_res.first_error(), nullptr);
  EXPECT_EQ(ro_res.first_error()->schema_path.to_string(), "/properties/id/readOnly");

  const auto dep_schema =
      js::Schema::compile(make_document(Json::object({
                              {"dependentRequired", Json::object({{"card", Json::array({"billing_address"})}})},
                          })))
          .value();
  const auto dep_res = dep_schema.validate(make_document(Json::object({{"card", "4111"}})).root());
  ASSERT_NE(dep_res.first_error(), nullptr);
  EXPECT_EQ(dep_res.first_error()->instance_path.to_string(), "/billing_address");
}

TEST(AuditPillar2Formats, uri_reference_colon_in_path_absolute_and_numeric_formats) {
  const auto checker = js::make_default_format_checker();
  // RFC 3986 §3.3/§4.2 allows `:` in the first segment of `path-absolute` (starts with `/`).
  EXPECT_TRUE(checker("uri-reference", "/items:batchGet"));

  const auto opts = js::make_format_validation_options();
  // JSON Schema `type: integer` admits `42.0`; `format: int32` must agree.
  const auto int32_schema =
      js::Schema::compile(make_document(Json::object({{"type", "integer"}, {"format", "int32"}}))).value();
  EXPECT_TRUE(int32_schema.validate(make_document(Json(42.0)).root(), opts).ok());

  // `format: int32` must not reject non-number members of a union type.
  const auto union_schema =
      js::Schema::compile(
          make_document(Json::object({{"type", Json::array({"integer", "string"})}, {"format", "int32"}})))
          .value();
  EXPECT_TRUE(union_schema.validate(make_document(Json("str-id")).root(), opts).ok());
}

// ============================================================================
// PILLAR 3: Validate-Pass -> C++ Struct Decode Consistency & Safety
// ============================================================================

struct AuditCat {
  std::string pet_type;
  std::string sound;
};

struct AuditDog {
  std::string pet_type;
  std::string sound;
  int metric = 0;
};

TEST(AuditPillar3Binding, discriminated_oneof_applies_matching_branch_defaults) {
  using Pet = std::variant<AuditCat, AuditDog>;

  oascpp::Bindings bindings;
  ASSERT_TRUE(
      bindings.bind<AuditCat>(oascpp::field("petType", &AuditCat::pet_type), oascpp::field("sound", &AuditCat::sound))
          .has_value());
  ASSERT_TRUE(bindings
                  .bind<AuditDog>(oascpp::field("petType", &AuditDog::pet_type),
                                  oascpp::field("sound", &AuditDog::sound), oascpp::field("metric", &AuditDog::metric))
                  .has_value());
  ASSERT_TRUE(
      bindings
          .bind_variant<Pet>("petType", oascpp::variant_case<AuditCat>("cat"), oascpp::variant_case<AuditDog>("dog"))
          .has_value());

  const auto compiled =
      js::compile_schema(
          make_document(Json::object({
              {"oneOf", Json::array({
                            Json::object({
                                {"type", "object"},
                                {"properties", Json::object({
                                                   {"petType", Json::object({{"const", "cat"}})},
                                                   {"sound", Json::object({{"type", "string"}, {"default", "meow"}})},
                                                   {"metric", Json::object({{"type", "string"}, {"default", "n/a"}})},
                                               })},
                                {"required", Json::array({"petType"})},
                            }),
                            Json::object({
                                {"type", "object"},
                                {"properties", Json::object({
                                                   {"petType", Json::object({{"const", "dog"}})},
                                                   {"sound", Json::object({{"type", "string"}, {"default", "woof"}})},
                                                   {"metric", Json::object({{"type", "integer"}, {"default", 10}})},
                                               })},
                                {"required", Json::array({"petType"})},
                            }),
                        })},
          })))
          .value();

  const auto dog_doc = make_document(Json::object({{"petType", "dog"}}));
  ASSERT_TRUE(js::validate(compiled, dog_doc.root()).ok());

  const auto res = bindings.decode<Pet>(dog_doc.root(), compiled, compiled.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  ASSERT_TRUE(std::holds_alternative<AuditDog>(res.value()));
  EXPECT_EQ(std::get<AuditDog>(res.value()).sound, "woof");
  EXPECT_EQ(std::get<AuditDog>(res.value()).metric, 10);
}

struct AuditNetConfig {
  std::string host;
  int port = 0;
};

struct AuditService {
  AuditNetConfig config;
};

TEST(AuditPillar3Binding, allof_shared_nested_object_merges_defaults_from_all_branches) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<AuditNetConfig>(oascpp::field("host", &AuditNetConfig::host),
                                        oascpp::field("port", &AuditNetConfig::port))
                  .has_value());
  ASSERT_TRUE(bindings.bind<AuditService>(oascpp::field("config", &AuditService::config)).has_value());

  const auto compiled =
      js::compile_schema(
          make_document(Json::object({
              {"$defs",
               Json::object({
                   {"Base",
                    Json::object({
                        {"type", "object"},
                        {"properties",
                         Json::object({
                             {"config", Json::object({
                                            {"type", "object"},
                                            {"properties",
                                             Json::object({
                                                 {"host", Json::object({{"type", "string"}, {"default", "localhost"}})},
                                             })},
                                        })},
                         })},
                    })},
               })},
              {"allOf",
               Json::array({
                   Json::object({{"$ref", "#/$defs/Base"}}),
                   Json::object({
                       {"type", "object"},
                       {"properties", Json::object({
                                          {"config", Json::object({
                                                         {"type", "object"},
                                                         {"properties", Json::object({
                                                                            {"port", Json::object({{"type", "integer"},
                                                                                                   {"default", 8080}})},
                                                                        })},
                                                     })},
                                      })},
                   }),
               })},
          })))
          .value();

  const auto input = make_document(Json::object({{"config", Json::object({})}}));
  ASSERT_TRUE(js::validate(compiled, input.root()).ok());

  const auto res = bindings.decode<AuditService>(input.root(), compiled, compiled.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  EXPECT_EQ(res->config.host, "localhost");
  EXPECT_EQ(res->config.port, 8080);
}

struct AuditTimeoutCfg {
  std::optional<int> timeout;
};

TEST(AuditPillar3Binding, pattern_properties_do_not_bleed_defaults_into_non_matching_fields) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<AuditTimeoutCfg>(oascpp::field("timeout", &AuditTimeoutCfg::timeout)).has_value());

  const auto compiled =
      js::compile_schema(
          make_document(Json::object({
              {"type", "object"},
              {"properties", Json::object({
                                 {"timeout", Json::object({{"type", "integer"}})},
                             })},
              {"patternProperties", Json::object({
                                        {"^x-", Json::object({{"type", "string"}, {"default", "custom"}})},
                                    })},
          })))
          .value();

  const auto input = make_document(Json::object({}));
  ASSERT_TRUE(js::validate(compiled, input.root()).ok());

  const auto res = bindings.decode<AuditTimeoutCfg>(input.root(), compiled, compiled.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  EXPECT_FALSE(res->timeout.has_value());
}

struct AuditUntaggedDog {
  std::string name;
  std::optional<int> bark_volume;
};

struct AuditUntaggedCat {
  std::string name;
  int lives = 0;
};

TEST(AuditPillar3Binding, untagged_variant_respects_oneof_branch_schema_disambiguation) {
  using Pet = std::variant<AuditUntaggedDog, AuditUntaggedCat>;

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<AuditUntaggedDog>(oascpp::field("name", &AuditUntaggedDog::name),
                                          oascpp::field("bark_volume", &AuditUntaggedDog::bark_volume))
                  .has_value());
  ASSERT_TRUE(bindings
                  .bind<AuditUntaggedCat>(oascpp::field("name", &AuditUntaggedCat::name),
                                          oascpp::field("lives", &AuditUntaggedCat::lives))
                  .has_value());

  const auto compiled =
      js::compile_schema(make_document(Json::object({
                             {"oneOf", Json::array({
                                           Json::object({
                                               {"type", "object"},
                                               {"properties", Json::object({
                                                                  {"name", Json::object({{"type", "string"}})},
                                                                  {"bark_volume", Json::object({{"type", "integer"}})},
                                                              })},
                                               {"required", Json::array({"name"})},
                                               {"additionalProperties", false},
                                           }),
                                           Json::object({
                                               {"type", "object"},
                                               {"properties", Json::object({
                                                                  {"name", Json::object({{"type", "string"}})},
                                                                  {"lives", Json::object({{"type", "integer"}})},
                                                              })},
                                               {"required", Json::array({"name", "lives"})},
                                               {"additionalProperties", false},
                                           }),
                                       })},
                         })))
          .value();

  const auto input = make_document(Json::object({{"name", "Whiskers"}, {"lives", 9}}));
  ASSERT_TRUE(js::validate(compiled, input.root()).ok());

  const auto res = bindings.decode<Pet>(input.root(), compiled, compiled.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  EXPECT_TRUE(std::holds_alternative<AuditUntaggedCat>(res.value()));
}

struct AuditNamed {
  std::string name;
};

struct AuditOtherNamed {
  std::string name;
};

TEST(AuditPillar3Binding, discriminated_variant_uses_schema_default_for_omitted_discriminator) {
  using NamedVariant = std::variant<AuditNamed, AuditOtherNamed>;

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<AuditNamed>(oascpp::field("name", &AuditNamed::name)).has_value());
  ASSERT_TRUE(bindings.bind<AuditOtherNamed>(oascpp::field("name", &AuditOtherNamed::name)).has_value());
  ASSERT_TRUE(bindings
                  .bind_variant<NamedVariant>("kind", oascpp::variant_case<AuditNamed>("cat"),
                                              oascpp::variant_case<AuditOtherNamed>("dog"))
                  .has_value());

  const auto compiled =
      js::compile_schema(make_document(Json::object({
                             {"type", "object"},
                             {"properties", Json::object({
                                                {"kind", Json::object({{"type", "string"}, {"default", "cat"}})},
                                                {"name", Json::object({{"type", "string"}})},
                                            })},
                             {"required", Json::array({"name"})},
                         })))
          .value();

  const auto input = make_document(Json::object({{"name", "Whiskers"}}));
  ASSERT_TRUE(js::validate(compiled, input.root()).ok());

  const auto res = bindings.decode<NamedVariant>(input.root(), compiled, compiled.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  EXPECT_TRUE(std::holds_alternative<AuditNamed>(res.value()));
}

struct AuditTierItem {
  std::string tier;
};

struct AuditEmpty {};

struct AuditRecursiveNode {
  std::vector<AuditRecursiveNode> children;
};

TEST(AuditPillar1OpenApi, media_type_full_wildcard_matches_any_media_type) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Any"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object({
           {"/events",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "getEvents"},
                     {"responses",
                      Json::object({
                          {"200",
                           Json::object({
                               {"description", "ok"},
                               {"content", Json::object({
                                               {"*/*", Json::object({{"schema", Json::object({{"type", "string"}})}})},
                                           })},
                           })},
                      })},
                 })},
            })},
       })},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  ASSERT_TRUE(doc.has_value());
  const auto op = doc->operation("getEvents");
  ASSERT_TRUE(op.has_value());
  EXPECT_TRUE(op->response(200, "text/plain").has_value());
  EXPECT_TRUE(op->response(200, "application/problem+json").has_value());
}

TEST(AuditPillar1OpenApi, intra_segment_suffix_path_template_routes_concrete_request_path) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Files"}, {"version", "1.0.0"}})},
      {"paths", Json::object({
                    {"/files/{name}.json",
                     Json::object({
                         {"get", Json::object({
                                     {"operationId", "getFile"},
                                     {"parameters", Json::array({Json::object({
                                                        {"name", "name"},
                                                        {"in", "path"},
                                                        {"required", true},
                                                        {"schema", Json::object({{"type", "string"}})},
                                                    })})},
                                     {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                                 })},
                     })},
                })},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  ASSERT_TRUE(doc.has_value());
  EXPECT_TRUE(doc->operation_by_path("GET", "/files/report.json").has_value());
  EXPECT_FALSE(doc->operation_by_path("GET", "/files/report.txt").has_value());
}

#if OASCPP_HAS_YAML_CPP
TEST(AuditPillar1Yaml, merge_keys_are_expanded_with_explicit_members_winning) {
  constexpr std::string_view yaml_text =
      "base: &base\n"
      "  x: 1\n"
      "  y: 2\n"
      "derived:\n"
      "  <<: *base\n"
      "  y: 3\n";
  const auto parsed = oascpp::adapters::yaml_cpp::try_parse(yaml_text);
  ASSERT_TRUE(parsed.has_value()) << (parsed ? "" : parsed.error().message);
  const auto derived = parsed->root().find("derived");
  ASSERT_TRUE(derived.is_object());
  EXPECT_EQ(derived.find("x").as_integer(), 1);
  EXPECT_EQ(derived.find("y").as_integer(), 3);
  EXPECT_FALSE(derived.find("<<").valid());
}

TEST(AuditPillar1Yaml, alias_expansion_respects_node_budget) {
  // A small alias DAG would expand to 2^29 nodes without a total-node budget.
  std::string bomb = "a0: &a0 [x, x]\n";
  for (int level = 1; level < 30; ++level) {
    const std::string name = std::to_string(level);
    const std::string previous = std::to_string(level - 1);
    bomb += "a" + name + ": &a" + name + " [*a" + previous + ", *a" + previous + "]\n";
  }
  const auto parsed = oascpp::adapters::yaml_cpp::try_parse(bomb, 128, 1000);
  EXPECT_FALSE(parsed.has_value());
  EXPECT_EQ(parsed.error().code, oascpp::CoreError::parse_error);
}
#endif

#if OASCPP_HAS_NLOHMANN_JSON
TEST(AuditPillar1Nlohmann, depth_limit_reports_parse_error) {
  const std::string deep = std::string(500, '[') + std::string(500, ']');
  const auto parsed = oascpp::adapters::nlohmann_json::try_parse(deep);
  EXPECT_FALSE(parsed.has_value());
  EXPECT_EQ(parsed.error().code, oascpp::CoreError::parse_error);
}
#endif

TEST(AuditPillar2Validator, unevaluated_properties_false_emits_specific_schema_error) {
  const auto schema =
      js::Schema::compile(make_document(Json::object({
                              {"type", "object"},
                              {"properties", Json::object({{"a", Json::object({{"type", "integer"}})}})},
                              {"unevaluatedProperties", false},
                          })))
          .value();
  const auto res = schema.validate(make_document(Json::object({{"a", 1}, {"extra", 2}})).root());
  ASSERT_FALSE(res.ok());
  EXPECT_EQ(res.first_error_code(), js::SchemaError::object_unevaluated_property);
  ASSERT_NE(res.first_error(), nullptr);
  EXPECT_EQ(res.first_error()->keyword, "unevaluatedProperties");
}

TEST(AuditPillar2Validator, max_contains_reports_specific_keyword) {
  const auto schema = js::Schema::compile(make_document(Json::object({
                                              {"type", "array"},
                                              {"contains", Json::object({{"type", "integer"}})},
                                              {"maxContains", 1},
                                          })))
                          .value();
  const auto res = schema.validate(make_document(Json::array({1, 2})).root());
  ASSERT_FALSE(res.ok());
  ASSERT_NE(res.first_error(), nullptr);
  EXPECT_EQ(res.first_error()->keyword, "maxContains");
}

TEST(AuditPillar2Regex, quantifier_and_class_escape_edge_cases) {
  // Literal `{...}` after a quantifier and after an atom is accepted.
  EXPECT_EQ(oascpp::regex::match_ecma_262("^a*{foo}$", "aa{foo}"), oascpp::regex::MatchResult::matched);
  // `\8` is an invalid escape, not a backreference.
  EXPECT_FALSE(oascpp::regex::is_valid_ecma_262("[\\8]"));
  // Control-character General_Category is covered.
  EXPECT_EQ(oascpp::regex::match_ecma_262("^\\p{Cc}+$", std::string_view("\x01\x7f", 2)),
            oascpp::regex::MatchResult::matched);
}

TEST(AuditPillar3Binding, recursive_schema_default_reports_error_instead_of_overflow) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<AuditRecursiveNode>(oascpp::field("children", &AuditRecursiveNode::children)).has_value());
  const auto compiled =
      js::compile_schema(
          make_document(Json::object({
              {"$defs",
               Json::object(
                   {{"Node", Json::object({
                                 {"type", "object"},
                                 {"properties",
                                  Json::object({{"children", Json::object({
                                                                 {"type", "array"},
                                                                 {"items", Json::object({{"$ref", "#/$defs/Node"}})},
                                                                 {"default", Json::array({Json::object({})})},
                                                             })}})},
                             })}})},
              {"$ref", "#/$defs/Node"},
          })))
          .value();
  const auto input = make_document(Json::object({}));
  ASSERT_TRUE(js::validate(compiled, input.root()).ok());
  const auto res = bindings.decode<AuditRecursiveNode>(input.root(), compiled, compiled.root());
  EXPECT_FALSE(res.has_value());
  ASSERT_NE(res.diagnostics().first_error(), nullptr);
  EXPECT_EQ(res.diagnostics().first_error_code(), oascpp::CoreError::circular_reference);
}

TEST(AuditPillar3Binding, monostate_variant_decodes_null) {
  using MaybeText = std::variant<std::string, std::monostate>;
  oascpp::Bindings bindings;
  const auto input = make_document(Json(nullptr));
  const auto res = bindings.decode<MaybeText>(input.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  EXPECT_TRUE(std::holds_alternative<std::monostate>(res.value()));
}

}  // namespace

OASCPP_STATIC_BIND(AuditTierItem, oascpp::static_field("tier", &AuditTierItem::tier));
OASCPP_STATIC_BIND_EMPTY(AuditEmpty);

namespace {

TEST(AuditPillar3Binding, target_decode_with_validation_options_preserves_document_decode_options) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "T"}, {"version", "1.0"}})},
      {"components",
       Json::object(
           {{"schemas",
             Json::object({
                 {"Item", Json::object({
                              {"type", "object"},
                              {"properties", Json::object({
                                                 {"tier", Json::object({{"type", "string"}, {"default", "free"}})},
                                             })},
                          })},
             })}})},
  }));

  oas::CompileOptions compile_opts;
  compile_opts.decode_options.apply_defaults = false;
  const auto doc = oas::Document::compile(std::move(spec), compile_opts).value();
  const auto target = doc.schema_target("Item").value();
  const auto empty_obj = make_document(Json::object({}));

  ASSERT_FALSE(target.decode<AuditTierItem>(empty_obj.root()).has_value());
  // Supplying custom ValidationOptions must not reset Document's apply_defaults=false!
  EXPECT_FALSE(target.decode<AuditTierItem>(empty_obj.root(), js::ValidationOptions{}).has_value());
}

TEST(AuditPillar3Binding, static_bind_empty_struct_decodes_object) {
  const auto input = make_document(Json::object({}));
  const auto res = oascpp::decode<AuditEmpty>(input.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
}

TEST(AuditPillar3Binding, allof_nested_object_default_injection_preserves_sibling_overlay) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<AuditNetConfig>(oascpp::field("host", &AuditNetConfig::host),
                                        oascpp::field("port", &AuditNetConfig::port))
                  .has_value());
  ASSERT_TRUE(bindings.bind<AuditService>(oascpp::field("config", &AuditService::config)).has_value());

  const auto compiled =
      js::compile_schema(
          make_document(Json::object({
              {"allOf",
               Json::array({
                   Json::object({
                       {"type", "object"},
                       {"properties",
                        Json::object({
                            {"config",
                             Json::object({
                                 {"type", "object"},
                                 {"default", Json::object({})},
                                 {"properties",
                                  Json::object({
                                      {"host", Json::object({{"type", "string"}, {"default", "localhost"}})},
                                  })},
                             })},
                        })},
                   }),
                   Json::object({
                       {"type", "object"},
                       {"properties",
                        Json::object({
                            {"config",
                             Json::object({
                                 {"type", "object"},
                                 {"properties",
                                  Json::object({
                                      {"port", Json::object({{"type", "integer"}, {"default", 8080}})},
                                  })},
                             })},
                        })},
                   }),
               })},
          })))
          .value();

  // Omitting `config` triggers default `{}` injection from allOf[0]; sibling
  // allOf[1] must remain in schema_overlay so `config.port` still gets 8080.
  const auto input = make_document(Json::object({}));
  ASSERT_TRUE(js::validate(compiled, input.root()).ok());
  const auto res = bindings.decode<AuditService>(input.root(), compiled, compiled.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  EXPECT_EQ(res->config.host, "localhost");
  EXPECT_EQ(res->config.port, 8080);
}

TEST(AuditPillar3Binding, untagged_variant_reversed_order_resolves_unambiguous_alternative) {
  // Variant alternatives in opposite order from schema `oneOf: [Dog, Cat]`.
  using ReversedPet = std::variant<AuditUntaggedCat, AuditUntaggedDog>;

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<AuditUntaggedDog>(oascpp::field("name", &AuditUntaggedDog::name),
                                          oascpp::field("bark_volume", &AuditUntaggedDog::bark_volume))
                  .has_value());
  ASSERT_TRUE(bindings
                  .bind<AuditUntaggedCat>(oascpp::field("name", &AuditUntaggedCat::name),
                                          oascpp::field("lives", &AuditUntaggedCat::lives))
                  .has_value());

  const auto compiled =
      js::compile_schema(make_document(Json::object({
                             {"oneOf",
                              Json::array({
                                  Json::object({
                                      {"type", "object"},
                                      {"properties",
                                       Json::object({
                                           {"name", Json::object({{"type", "string"}})},
                                           {"bark_volume", Json::object({{"type", "integer"}})},
                                       })},
                                      {"required", Json::array({"name"})},
                                      {"additionalProperties", false},
                                  }),
                                  Json::object({
                                      {"type", "object"},
                                      {"properties",
                                       Json::object({
                                           {"name", Json::object({{"type", "string"}})},
                                           {"lives", Json::object({{"type", "integer"}})},
                                       })},
                                      {"required", Json::array({"name", "lives"})},
                                      {"additionalProperties", false},
                                  }),
                              })},
                         })))
          .value();

  const auto dog_input = make_document(Json::object({{"name", "Fido"}, {"bark_volume", 5}}));
  ASSERT_TRUE(js::validate(compiled, dog_input.root()).ok());
  const auto res = bindings.decode<ReversedPet>(dog_input.root(), compiled, compiled.root());
  ASSERT_TRUE(res.has_value()) << (res ? "" : res.diagnostics().summary());
  EXPECT_TRUE(std::holds_alternative<AuditUntaggedDog>(res.value()));
}

TEST(AuditPillar2Validator, oneof_partial_readonly_does_not_exempt_required_property) {
  const auto schema =
      js::Schema::compile(make_document(Json::object({
                              {"type", "object"},
                              {"required", Json::array({"value"})},
                              {"properties",
                               Json::object({
                                   {"value",
                                    Json::object({
                                        {"oneOf",
                                         Json::array({
                                             Json::object({{"type", "string"}, {"readOnly", true}}),
                                             Json::object({{"type", "integer"}}),
                                         })},
                                    })},
                               })},
                          })))
          .value();
  js::ValidationOptions req_opts;
  req_opts.access_mode = js::AccessMode::request;
  const auto res = schema.validate(make_document(Json::object({})).root(), req_opts);
  EXPECT_FALSE(res.ok());
  EXPECT_EQ(res.first_error_code(), js::SchemaError::object_required);
}

TEST(AuditPillar1Core, document_builder_rejects_attaching_root_node_as_child) {
  oascpp::DocumentBuilder builder;
  const auto root = builder.make_string("first");
  const auto container = builder.make_object();
  const auto link = builder.try_append_member(container, "x", root);
  EXPECT_FALSE(link.has_value());
  EXPECT_EQ(link.error().code, oascpp::CoreError::circular_reference);
}

TEST(AuditPillar1OpenApi, malformed_nested_brace_path_template_does_not_match) {
  auto spec = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "BadBrace"}, {"version", "1.0.0"}})},
      {"paths", Json::object({
                    {"/{a{b}", Json::object({
                                   {"get", Json::object({
                                               {"operationId", "bad"},
                                               {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})},
                                           })},
                               })},
                })},
  }));
  const auto doc = oas::Document::compile(std::move(spec));
  ASSERT_TRUE(doc.has_value());
  EXPECT_FALSE(doc->operation_by_path("GET", "/hello").has_value());
}

#if OASCPP_HAS_YAML_CPP
TEST(AuditPillar1Yaml, merge_key_pyramid_respects_node_budget) {
  std::string yaml = "a0: &a0 { k0: 1 }\n";
  for (int i = 1; i <= 25; ++i) {
    yaml += "a" + std::to_string(i) + ": &a" + std::to_string(i) + " { <<: [*a" + std::to_string(i - 1) + ", *a" +
            std::to_string(i - 1) + "] }\n";
  }
  const auto parsed = oascpp::adapters::yaml_cpp::try_parse(yaml, 128, 1000);
  EXPECT_FALSE(parsed.has_value());
  EXPECT_EQ(parsed.error().code, oascpp::CoreError::parse_error);
}
#endif

}  // namespace
