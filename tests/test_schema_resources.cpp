#include <gtest/gtest.h>

#include <memory>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaResources, mixes_per_resource_dialects_and_vocabularies_in_one_graph) {
  js::SchemaRegistry registry;
  // Custom meta-schema that turns on format-assertion.
  auto assert_meta = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/meta-format-assert"},
      {"$vocabulary", Json::object({
                          {"https://json-schema.org/draft/2020-12/vocab/core", true},
                          {"https://json-schema.org/draft/2020-12/vocab/applicator", true},
                          {"https://json-schema.org/draft/2020-12/vocab/validation", true},
                          {"https://json-schema.org/draft/2020-12/vocab/format-assertion", true},
                      })},
  })));
  ASSERT_TRUE(registry.add("https://example.com/meta-format-assert", assert_meta).has_value());

  // External resource that uses the format-assertion meta-schema.
  auto strict_email = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/strict-email.json"},
      {"$schema", "https://example.com/meta-format-assert"},
      {"type", "string"},
      {"format", "email"},
  })));
  ASSERT_TRUE(registry.add("https://example.com/strict-email.json", strict_email).has_value());

  // Root uses standard 2020-12 (format is annotation-only), but references strict_email.
  const auto root = make_document(Json::object({
      {"$schema", "https://json-schema.org/draft/2020-12/schema"},
      {"type", "object"},
      {"properties", Json::object({
                         {"loose", Json::object({{"type", "string"}, {"format", "email"}})},
                         {"strict", Json::object({{"$ref", "https://example.com/strict-email.json"}})},
                     })},
  }));

  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  opts.registry = &registry;
  const auto compiled = js::Schema::compile(root, opts);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  js::ValidationOptions vopts;
  vopts.format_checker = [](std::string_view fmt, std::string_view val) {
    return fmt == "email" && val.find('@') != std::string_view::npos;
  };
  // `loose` is in 2020-12 (annotation-only), so "not-email" passes; `strict` asserts format.
  EXPECT_TRUE(compiled.value()
                  .validate(make_document(Json::object({{"loose", "not-email"}, {"strict", "a@b.com"}})).root(), vopts)
                  .ok());
  EXPECT_FALSE(
      compiled.value()
          .validate(make_document(Json::object({{"loose", "not-email"}, {"strict", "not-email"}})).root(), vopts)
          .ok());
}

TEST(OascppSchemaResources, default_dialect_applies_to_resources_without_dollar_schema) {
  const auto doc = make_document(Json::object({
      {"components", Json::object({
                         {"schemas", Json::object({
                                         {"Item", Json::object({{"type", "string"}})},
                                     })},
                     })},
  }));
  js::CompileOptions opts;
  opts.default_dialect = js::Dialect::openapi31;
  js::SchemaCompileSession session(doc, opts);
  const auto entry = session.add_entry_by_reference("#/components/schemas/Item", "");
  ASSERT_TRUE(entry.has_value()) << entry.error().message;
  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  EXPECT_EQ(compiled->view(*entry).dialect(), js::Dialect::openapi31);
}

TEST(OascppSchemaResources, unsupported_dialect_in_subresource_reports_uri) {
  const auto doc = make_document(Json::object({
      {"$id", "https://example.com/root.json"},
      {"$defs", Json::object({
                    {"legacy", Json::object({
                                   {"$id", "https://example.com/legacy.json"},
                                   {"$schema", "http://json-schema.org/draft-07/schema#"},
                                   {"type", "string"},
                               })},
                })},
      {"$ref", "https://example.com/legacy.json"},
  }));
  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  const auto compiled = js::Schema::compile(doc, opts);
  EXPECT_FALSE(compiled.has_value());
  EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::unsupported_dialect);
  EXPECT_NE(compiled.error().message.find("https://example.com/legacy.json"), std::string::npos);
}

TEST(OascppSchemaResources, discovers_id_and_anchor_inside_non_schema_document_regardless_of_entry_order) {
  // OpenAPI-shaped root: root is NOT a schema; components/schemas/* are.
  const auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Pets"}, {"version", "1.0"}})},
      {"components",
       Json::object({
           {"schemas", Json::object({
                           {"Pet", Json::object({
                                       {"type", "object"},
                                       {"properties",
                                        Json::object({
                                            {"tag", Json::object({{"$ref", "https://example.com/tag.json#tagAnchor"}})},
                                        })},
                                       {"required", Json::array({"tag"})},
                                   })},
                           {"Tag", Json::object({
                                       {"$id", "https://example.com/tag.json"},
                                       {"$defs", Json::object({
                                                     {"inner", Json::object({
                                                                   {"$anchor", "tagAnchor"},
                                                                   {"type", "string"},
                                                                   {"minLength", 3},
                                                               })},
                                                 })},
                                   })},
                       })},
       })},
  }));

  // Deliberately register Pet BEFORE Tag so Pet's $ref must be resolved at finish().
  js::SchemaCompileSession session(doc);
  const auto pet_id = session.add_entry_by_reference("#/components/schemas/Pet", "");
  ASSERT_TRUE(pet_id.has_value()) << pet_id.error().message;
  const auto tag_id = session.add_entry_by_reference("#/components/schemas/Tag", "");
  ASSERT_TRUE(tag_id.has_value()) << tag_id.error().message;
  static_cast<void>(tag_id);

  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  const js::Validator validator(compiled.value());
  EXPECT_TRUE(validator.validate(pet_id.value(), make_document(Json::object({{"tag", "dog"}})).root()).ok());
  EXPECT_FALSE(validator.validate(pet_id.value(), make_document(Json::object({{"tag", "no"}})).root()).ok());
}

TEST(OascppSchemaResources, unresolved_anchor_error_explains_compiled_subtree_scope) {
  const auto doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"components", Json::object({
                         {"schemas", Json::object({
                                         {"A", Json::object({{"$ref", "#missingAnchor"}})},
                                     })},
                     })},
  }));
  js::SchemaCompileSession session(doc);
  const auto a = session.add_entry_by_reference("#/components/schemas/A", "");
  static_cast<void>(a);
  // Either fails during add_entry or at finish(); finish() must report unresolved_reference.
  const auto finished = std::move(session).finish();
  EXPECT_FALSE(finished.has_value());
  EXPECT_EQ(finished.error().code, oascpp::schema::SchemaError::unresolved_reference);
  EXPECT_NE(finished.error().message.find("compiled schema subtrees"), std::string::npos);
}

}  // namespace
