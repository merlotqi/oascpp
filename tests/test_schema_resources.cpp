#include <gtest/gtest.h>

#include <memory>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ErrorCode;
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
  EXPECT_TRUE(compiled.value().validate(
      make_document(Json::object({{"loose", "not-email"}, {"strict", "a@b.com"}})).root(), vopts).ok());
  EXPECT_FALSE(compiled.value().validate(
      make_document(Json::object({{"loose", "not-email"}, {"strict", "not-email"}})).root(), vopts).ok());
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
  const js::SchemaNode& node = compiled.value().node(entry.value());
  EXPECT_EQ(compiled.value().resource(node.resource_id).dialect, js::Dialect::openapi31);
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
  EXPECT_EQ(compiled.error().code, ErrorCode::unsupported_dialect);
  EXPECT_NE(compiled.error().message.find("https://example.com/legacy.json"), std::string::npos);
}

}  // namespace
