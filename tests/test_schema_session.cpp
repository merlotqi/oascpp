#include <gtest/gtest.h>

#include <oascpp/schema/schema.hpp>
#include <thread>
#include <vector>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ErrorCode;
using oascpp_test::Json;
using oascpp_test::make_document;

TEST(OascppSchemaSession, validates_from_explicit_schema_id_and_rejects_foreign_id) {
  const auto doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
          {"name", Json::object({{"type", "string"}, {"minLength", 2}})},
          {"age", Json::object({{"type", "integer"}, {"minimum", 0}})},
      })},
  }));
  const auto compiled = js::compile_schema(doc, doc.root());
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& graph = compiled.value();

  EXPECT_TRUE(graph.contains(graph.root()));
  EXPECT_FALSE(graph.contains(js::no_schema));
  EXPECT_FALSE(graph.contains(static_cast<js::SchemaId>(graph.size())));

  // Pick the compiled `name` property subschema directly by SchemaId.
  const js::SchemaNode& root_node = graph.node(graph.root());
  js::SchemaId name_id = js::no_schema;
  for (std::uint32_t i = 0; i < root_node.properties.count; ++i) {
    const js::MemberEntry& member = graph.member_at(root_node.properties, i);
    if (graph.key(member) == "name") {
      name_id = member.schema;
    }
  }
  ASSERT_NE(name_id, js::no_schema);

  const js::Validator validator(graph);
  EXPECT_TRUE(validator.validate(name_id, make_document(Json("alice")).root()).ok());
  EXPECT_FALSE(validator.validate(name_id, make_document(Json("a")).root()).ok());

  const auto bad_entry = validator.validate(static_cast<js::SchemaId>(graph.size() + 5), make_document(Json("x")).root());
  EXPECT_FALSE(bad_entry.ok());
  EXPECT_EQ(bad_entry.first_error_code(), ErrorCode::schema_invalid);
  EXPECT_EQ(bad_entry.first_error()->message, "entry schema is not part of this compiled graph");

  const auto eval_bad = validator.evaluate(js::no_schema, make_document(Json("x")).root());
  EXPECT_FALSE(eval_bad.ok());
  EXPECT_EQ(eval_bad.first_error_code(), ErrorCode::schema_invalid);
}

TEST(OascppSchemaSession, validates_different_entries_concurrently_on_one_validator) {
  const auto doc = make_document(Json::object({
      {"properties", Json::object({
          {"s", Json::object({{"type", "string"}})},
          {"n", Json::object({{"type", "integer"}})},
      })},
  }));
  const auto compiled = js::compile_schema(doc, doc.root());
  ASSERT_TRUE(compiled.has_value());
  const js::CompiledSchema& graph = compiled.value();
  const js::SchemaNode& root_node = graph.node(graph.root());
  js::SchemaId s_id = js::no_schema;
  js::SchemaId n_id = js::no_schema;
  for (std::uint32_t i = 0; i < root_node.properties.count; ++i) {
    const js::MemberEntry& m = graph.member_at(root_node.properties, i);
    if (graph.key(m) == "s") s_id = m.schema;
    if (graph.key(m) == "n") n_id = m.schema;
  }
  ASSERT_NE(s_id, js::no_schema);
  ASSERT_NE(n_id, js::no_schema);

  const js::Validator validator(graph);
  const auto str_doc = make_document(Json("ok"));
  const auto int_doc = make_document(Json(42));

  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&, t]() {
      for (int i = 0; i < 200; ++i) {
        if ((t + i) % 2 == 0) {
          EXPECT_TRUE(validator.validate(s_id, str_doc.root()).ok());
          EXPECT_FALSE(validator.validate(s_id, int_doc.root()).ok());
        } else {
          EXPECT_TRUE(validator.validate(n_id, int_doc.root()).ok());
          EXPECT_FALSE(validator.validate(n_id, str_doc.root()).ok());
        }
      }
    });
  }
  for (std::thread& th : threads) {
    th.join();
  }
}

}  // namespace
