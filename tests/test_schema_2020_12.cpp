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

TEST(Oascpp202012, collects_metadata_annotations_and_rolls_back_failed_branches) {
  const auto doc = make_document(Json::object({
      {"title", "Root"},
      {"anyOf", Json::array({
          Json::object({{"type", "integer"}, {"default", 1}}),
          Json::object({{"type", "string"}, {"default", "hello"}}),
      })},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  js::ValidationOptions opts;
  opts.output_format = js::OutputFormat::basic;
  const auto eval = schema.value().evaluate(make_document(Json("world")).root(), opts);
  ASSERT_TRUE(eval.ok());

  bool saw_root_title = false;
  bool saw_string_default = false;
  bool saw_int_default = false;
  for (const auto& ann : eval.annotations) {
    if (ann.keyword == "title") {
      saw_root_title = true;
    } else if (ann.keyword == "default") {
      const auto ref = std::get<js::DocumentRef>(ann.value.data);
      const auto view = schema.value().compiled().value_view(ref);
      if (view.is_string() && view.as_string() == "hello") {
        saw_string_default = true;
      }
      if (view.is_integer()) {
        saw_int_default = true;
      }
    }
  }
  EXPECT_TRUE(saw_root_title);
  EXPECT_TRUE(saw_string_default);
  EXPECT_FALSE(saw_int_default);
}

TEST(Oascpp202012, builds_detailed_output_tree) {
  const auto doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({{"name", Json::object({{"type", "string"}, {"title", "Name"}})}})},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  js::ValidationOptions opts;
  opts.output_format = js::OutputFormat::detailed;
  const auto eval = schema.value().evaluate(make_document(Json::object({{"name", "pet"}})).root(), opts);
  ASSERT_TRUE(eval.ok());
  ASSERT_TRUE(eval.output.has_value());
  EXPECT_TRUE(eval.output->valid);
}

TEST(Oascpp202012, enforces_unevaluated_properties_across_allof_and_anyof) {
  const auto doc = make_document(Json::object({
      {"allOf", Json::array({
          Json::object({{"properties", Json::object({{"a", Json::object({{"type", "integer"}})}})}}),
      })},
      {"anyOf", Json::array({
          Json::object({{"properties", Json::object({{"b", Json::object({{"type", "string"}})}})}}),
          Json::object({{"properties", Json::object({{"c", Json::object({{"type", "boolean"}})}})}}),
      })},
      {"unevaluatedProperties", false},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  EXPECT_TRUE(schema.value().validate(make_document(Json::object({{"a", 1}, {"b", "ok"}, {"c", true}})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::object({{"a", 1}, {"b", "ok"}, {"extra", 9}})).root()).ok());
}

TEST(Oascpp202012, enforces_unevaluated_items_with_prefix_items_and_contains) {
  const auto doc = make_document(Json::object({
      {"prefixItems", Json::array({Json::object({{"type", "string"}})})},
      {"contains", Json::object({{"const", "special"}})},
      {"unevaluatedItems", false},
  }));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  EXPECT_TRUE(schema.value().validate(make_document(Json::array({"first", "special"})).root()).ok());
  EXPECT_FALSE(schema.value().validate(make_document(Json::array({"first", "special", "extra"})).root()).ok());
}

}  // namespace
