#include <gtest/gtest.h>

#include <memory>
#include <oascpp/schema/schema.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(Oascpp202012, registry_stores_and_finds_documents_by_canonical_uri) {
  js::SchemaRegistry registry;
  auto doc = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({{"type", "string"}})));
  ASSERT_TRUE(registry.add("https://example.com/types/str.json#", doc).has_value());
  EXPECT_TRUE(registry.contains("https://example.com/types/str.json"));
  EXPECT_EQ(registry.find("https://example.com/types/str.json"), doc);
  EXPECT_EQ(registry.find("https://example.com/missing.json"), nullptr);
}

TEST(Oascpp202012, resolves_embedded_id_and_relative_ref) {
  const auto doc = make_document(Json::object({
      {"$id", "https://example.com/root.json"},
      {"$defs", Json::object({
          {"inner", Json::object({
              {"$id", "nested/item.json"},
              {"type", "integer"},
              {"minimum", 10},
          })},
      })},
      {"$ref", "nested/item.json"},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value()) << schema.error().message;
  EXPECT_TRUE(schema.value().validate(make_document(Json(12)).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json(5)).root()).ok());
}

TEST(Oascpp202012, resolves_external_ref_via_registry_and_loader) {
  js::SchemaRegistry registry;
  auto ext = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$defs", Json::object({{"pos", Json::object({{"type", "integer"}, {"minimum", 1}})}})},
  })));
  ASSERT_TRUE(registry.add("https://example.com/common.json", ext).has_value());

  js::CompileOptions options;
  options.registry = &registry;
  options.document_loader = [](std::string_view uri) -> oascpp::Result<std::shared_ptr<const oascpp::ParsedDocument>> {
    if (uri == "https://example.com/dynamic.json") {
      return std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({{"type", "string"}})));
    }
    return oascpp::Error{oascpp::ErrorCode::unresolved_reference, "not found"};
  };

  const auto root = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
          {"id", Json::object({{"$ref", "https://example.com/common.json#/$defs/pos"}})},
          {"name", Json::object({{"$ref", "https://example.com/dynamic.json"}})},
      })},
  }));
  const auto schema = js::Schema::compile(root, options);
  ASSERT_TRUE(schema.has_value()) << schema.error().message;
  EXPECT_TRUE(schema.value().validate(make_document(Json::object({{"id", 1}, {"name", "a"}})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::object({{"id", 0}, {"name", "a"}})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::object({{"id", 1}, {"name", 42}})).root()).ok());
}

TEST(Oascpp202012, resolves_dynamic_ref_from_outermost_dynamic_scope) {
  const auto doc = make_document(Json::object({
      {"$id", "https://example.com/extended-list.json"},
      {"$defs", Json::object({
          {"meta", Json::object({
              {"$dynamicAnchor", "item"},
              {"type", "string"},
          })},
          {"base-list", Json::object({
              {"$id", "https://example.com/base-list.json"},
              {"type", "array"},
              {"items", Json::object({{"$dynamicRef", "#item"}})},
              {"$defs", Json::object({
                  {"default-item", Json::object({
                      {"$dynamicAnchor", "item"},
                      {"type", "integer"},
                  })},
              })},
          })},
      })},
      {"$ref", "https://example.com/base-list.json"},
  }));

  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value()) << schema.error().message;

  const auto strings = make_document(Json::array({"a", "b"}));
  const auto ints = make_document(Json::array({1, 2}));
  EXPECT_TRUE(schema.value().validate(strings.root()).ok());
  EXPECT_FALSE(schema.value().validate(ints.root()).ok());
}

}  // namespace
