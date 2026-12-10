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

}  // namespace
