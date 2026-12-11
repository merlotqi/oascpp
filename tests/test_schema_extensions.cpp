#include <gtest/gtest.h>

#include <memory>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaExtensions, captures_oas31_base_vocabulary_keywords_and_emits_annotations) {
  const auto doc = make_document(Json::object({
      {"$schema", "https://spec.openapis.org/oas/3.1/dialect/base"},
      {"type", "object"},
      {"discriminator", Json::object({{"propertyName", "petType"}})},
      {"xml", Json::object({{"name", "pet"}})},
      {"externalDocs", Json::object({{"url", "https://example.com/docs"}})},
      {"example", Json::object({{"petType", "cat"}})},
  }));

  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  const auto compiled = js::Schema::compile(doc, opts);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  const js::CompiledSchema& graph = compiled.value().compiled();
  const oascpp::ValueView disc = graph.keyword_value(graph.root(), "discriminator");
  ASSERT_TRUE(disc.is_object());
  EXPECT_EQ(disc.find("propertyName").as_string(), "petType");
  EXPECT_TRUE(graph.keyword_value(graph.root(), "xml").is_object());
  EXPECT_TRUE(graph.keyword_value(graph.root(), "externalDocs").is_object());
  EXPECT_TRUE(graph.keyword_value(graph.root(), "example").is_object());
  EXPECT_FALSE(graph.keyword_value(graph.root(), "nonexistent").valid());

  js::ValidationOptions vopts;
  vopts.output_format = js::OutputFormat::basic;
  const auto eval = compiled.value().evaluate(make_document(Json::object({{"petType", "cat"}})).root(), vopts);
  ASSERT_TRUE(eval.ok());
  bool saw_disc = false;
  for (const auto& ann : eval.annotations) {
    if (ann.keyword == "discriminator") saw_disc = true;
  }
  EXPECT_TRUE(saw_disc);
}

TEST(OascppSchemaExtensions, accepts_registered_required_extension_vocabulary_and_rejects_unregistered) {
  js::SchemaRegistry registry;
  auto meta = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/meta-ext"},
      {"$vocabulary", Json::object({
          {"https://json-schema.org/draft/2020-12/vocab/core", true},
          {"https://json-schema.org/draft/2020-12/vocab/validation", true},
          {"https://example.com/vocab/custom", true},
      })},
  })));
  ASSERT_TRUE(registry.add("https://example.com/meta-ext", meta).has_value());

  const auto doc = make_document(Json::object({
      {"$schema", "https://example.com/meta-ext"},
      {"type", "string"},
      {"x-owner", "platform"},
  }));

  // Without registration -> unsupported_dialect.
  js::CompileOptions fail_opts;
  fail_opts.dialect = js::Dialect::auto_detect;
  fail_opts.registry = &registry;
  const auto failed = js::Schema::compile(doc, fail_opts);
  EXPECT_FALSE(failed.has_value());
  EXPECT_EQ(failed.error().code, ErrorCode::unsupported_dialect);

  // With registration -> succeeds and captures `x-owner`.
  js::CompileOptions ok_opts = fail_opts;
  ok_opts.extension_vocabularies.push_back({"https://example.com/vocab/custom", {"x-owner"}});
  const auto compiled = js::Schema::compile(doc, ok_opts);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oascpp::ValueView owner = compiled.value().compiled().keyword_value(compiled.value().compiled().root(), "x-owner");
  ASSERT_TRUE(owner.is_string());
  EXPECT_EQ(owner.as_string(), "platform");
}

}  // namespace
