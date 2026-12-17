#include <gtest/gtest.h>

#include <memory>
#include <oascpp/document_builder.hpp>
#include <oascpp/schema/schema.hpp>
#include <string>
#include <thread>
#include <vector>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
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
  const auto compiled = js::compile_schema(doc);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& graph = compiled.value();

  EXPECT_TRUE(graph.contains(graph.root()));
  EXPECT_FALSE(graph.contains(js::no_schema));
  EXPECT_FALSE(graph.contains(static_cast<js::SchemaId>(graph.size())));

  // Pick the compiled `name` property subschema directly via SchemaView.
  const js::SchemaView name_view = graph.root_view().property("name");
  ASSERT_TRUE(name_view.valid());
  const js::SchemaId name_id = name_view.id();

  const js::Validator validator(graph);
  EXPECT_TRUE(validator.validate(name_id, make_document(Json("alice")).root()).ok());
  EXPECT_FALSE(validator.validate(name_id, make_document(Json("a")).root()).ok());

  const auto bad_entry =
      validator.validate(static_cast<js::SchemaId>(graph.size() + 5), make_document(Json("x")).root());
  EXPECT_FALSE(bad_entry.ok());
  EXPECT_EQ(bad_entry.first_error_code(), oascpp::schema::SchemaError::schema_invalid);
  EXPECT_EQ(bad_entry.first_error()->message, "entry schema is not part of this compiled graph");

  const auto eval_bad = validator.evaluate(js::no_schema, make_document(Json("x")).root());
  EXPECT_FALSE(eval_bad.ok());
  EXPECT_EQ(eval_bad.first_error_code(), oascpp::schema::SchemaError::schema_invalid);
}

TEST(OascppSchemaSession, validates_different_entries_concurrently_on_one_validator) {
  const auto doc = make_document(Json::object({
      {"properties", Json::object({
                         {"s", Json::object({{"type", "string"}})},
                         {"n", Json::object({{"type", "integer"}})},
                     })},
  }));
  const auto compiled = js::compile_schema(doc);
  ASSERT_TRUE(compiled.has_value());
  const js::CompiledSchema& graph = compiled.value();
  const js::SchemaId s_id = graph.root_view().property("s").id();
  const js::SchemaId n_id = graph.root_view().property("n").id();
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

TEST(OascppSchemaSession, shares_ref_memo_across_multiple_entries_in_one_session) {
  const auto doc = make_document(Json::object({
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"Id", Json::object({{"type", "integer"}, {"minimum", 1}})},
                {"Pet", Json::object({
                            {"type", "object"},
                            {"properties", Json::object({{"id", Json::object({{"$ref", "#/components/schemas/Id"}})}})},
                            {"required", Json::array({"id"})},
                        })},
                {"Owner",
                 Json::object({
                     {"type", "object"},
                     {"properties", Json::object({{"petId", Json::object({{"$ref", "#/components/schemas/Id"}})}})},
                     {"required", Json::array({"petId"})},
                 })},
            })},
       })},
  }));

  js::SchemaCompileSession session(doc);
  const auto id_entry = session.add_entry_by_reference("#/components/schemas/Id", "");
  const auto pet_entry = session.add_entry_by_reference("#/components/schemas/Pet", "");
  const auto owner_entry = session.add_entry_by_reference("#/components/schemas/Owner", "");
  ASSERT_TRUE(id_entry.has_value()) << id_entry.error().message;
  ASSERT_TRUE(pet_entry.has_value()) << pet_entry.error().message;
  ASSERT_TRUE(owner_entry.has_value()) << owner_entry.error().message;

  // Adding the same location twice returns the exact same SchemaId.
  const auto id_again = session.add_entry_by_reference("#/components/schemas/Id", "");
  ASSERT_TRUE(id_again.has_value());
  EXPECT_EQ(id_again.value(), id_entry.value());

  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& graph = compiled.value();
  EXPECT_EQ(graph.entry_count(), 3u);
  EXPECT_EQ(graph.root(), id_entry.value());

  // Both Pet.id and Owner.petId point to the exact same compiled Id node.
  const js::Validator validator(graph);
  EXPECT_TRUE(validator.validate(pet_entry.value(), make_document(Json::object({{"id", 5}})).root()).ok());
  EXPECT_FALSE(validator.validate(pet_entry.value(), make_document(Json::object({{"id", 0}})).root()).ok());
  EXPECT_TRUE(validator.validate(owner_entry.value(), make_document(Json::object({{"petId", 7}})).root()).ok());
  EXPECT_FALSE(validator.validate(owner_entry.value(), make_document(Json::object({{"petId", "bad"}})).root()).ok());
}

TEST(OascppSchemaSession, poisons_session_on_first_error) {
  const auto doc = make_document(Json::object({
      {"good", Json::object({{"type", "string"}})},
      {"bad", Json::object({{"type", 123}})},
  }));
  js::SchemaCompileSession session(doc);
  const auto bad = session.add_entry(js::DocumentRef{0, doc.root().find("bad").index()});
  EXPECT_FALSE(bad.has_value());
  EXPECT_EQ(bad.error().code, oascpp::schema::SchemaError::schema_invalid);

  const auto after = session.add_entry(js::DocumentRef{0, doc.root().find("good").index()});
  EXPECT_FALSE(after.has_value());
  EXPECT_EQ(after.error().code, oascpp::schema::SchemaError::schema_invalid);

  const auto finished = std::move(session).finish();
  EXPECT_FALSE(finished.has_value());
  EXPECT_EQ(finished.error().code, oascpp::schema::SchemaError::schema_invalid);
}

TEST(OascppSchemaSession, add_document_allows_cross_document_entries) {
  const auto root_doc = make_document(Json::object({
      {"entry", Json::object({{"$ref", "https://example.com/types.json#/$defs/Positive"}})},
  }));
  auto types_doc = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$defs", Json::object({{"Positive", Json::object({{"type", "integer"}, {"minimum", 1}})}})},
  })));

  js::SchemaCompileSession session(root_doc);
  const auto doc_idx = session.add_document("https://example.com/types.json", types_doc);
  ASSERT_TRUE(doc_idx.has_value()) << doc_idx.error().message;
  EXPECT_EQ(doc_idx.value(), 1u);

  const auto entry = session.add_entry(js::DocumentRef{0, root_doc.root().find("entry").index()});
  ASSERT_TRUE(entry.has_value()) << entry.error().message;

  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  EXPECT_TRUE(js::validate(compiled.value(), entry.value(), make_document(Json(3)).root()).ok());
  EXPECT_FALSE(js::validate(compiled.value(), entry.value(), make_document(Json(0)).root()).ok());
}

TEST(OascppSchemaSession, compiles_ten_thousand_distinct_entries) {
  oascpp::DocumentBuilder builder;
  const auto root_id = builder.make_object();
  std::vector<std::uint32_t> node_indices;
  node_indices.reserve(10000);
  for (int i = 0; i < 10000; ++i) {
    const auto schema_obj = builder.make_object();
    static_cast<void>(builder.append_member(schema_obj, "type", builder.make_string("integer")));
    static_cast<void>(builder.append_member(schema_obj, "minimum", builder.make_integer(i)));
    static_cast<void>(builder.append_member(root_id, "s" + std::to_string(i), schema_obj));
    node_indices.push_back(schema_obj);
  }
  const oascpp::ParsedDocument doc = builder.finish();

  js::SchemaCompileSession session(doc);
  js::SchemaId last_id = js::no_schema;
  for (std::uint32_t idx : node_indices) {
    const auto r = session.add_entry(js::DocumentRef{0, idx});
    ASSERT_TRUE(r.has_value()) << r.error().message;
    last_id = r.value();
  }
  const auto compiled = std::move(session).finish();
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  EXPECT_EQ(compiled.value().entry_count(), 10000u);
  EXPECT_TRUE(js::validate(compiled.value(), last_id, make_document(Json(9999)).root()).ok());
  EXPECT_FALSE(js::validate(compiled.value(), last_id, make_document(Json(9998)).root()).ok());
}

TEST(OascppSchemaSession, compiled_schema_owns_document_after_source_destroyed) {
  js::CompiledSchema surviving;
  {
    auto temporary_doc = make_document(Json::object({
        {"title", "User"},
        {"description", "A user record"},
        {"type", "object"},
        {"properties", Json::object({
                           {"role", Json::object({{"type", "string"}, {"default", "guest"}})},
                           {"tags", Json::object({{"type", "array"}, {"items", Json::object({{"type", "string"}})}})},
                       })},
        {"required", Json::array({"role"})},
    }));
    auto res = js::compile_schema(std::move(temporary_doc));
    ASSERT_TRUE(res.has_value());
    surviving = std::move(*res);
  }
  // Original ParsedDocument scope is gone; surviving CompiledSchema and SchemaView stay valid.
  EXPECT_TRUE(surviving.valid());
  EXPECT_EQ(surviving.entry(999), js::no_schema);
  static_assert(noexcept(surviving.entry(0)));

  const js::SchemaView root = surviving.root_view();
  ASSERT_TRUE(root.valid());
  EXPECT_EQ(root.dialect(), js::Dialect::draft2020_12);
  EXPECT_EQ(root.title(), std::string_view("User"));
  EXPECT_EQ(root.description(), std::string_view("A user record"));
  EXPECT_EQ(root.types().possible_types, js::type_bit_object);
  EXPECT_TRUE(root.source().is_object());

  const js::SchemaView role = root.property("role");
  ASSERT_TRUE(role.valid());
  EXPECT_EQ(role.schema_path(), std::string_view("/properties/role"));
  EXPECT_TRUE(role.default_value().is_string());
  EXPECT_EQ(role.default_value().as_string(), std::string_view("guest"));

  const js::SchemaView tag_item = root.property("tags").item(0);
  ASSERT_TRUE(tag_item.valid());
  EXPECT_EQ(tag_item.types().possible_types, js::type_bit_string);

  EXPECT_FALSE(root.property("missing").valid());

  EXPECT_TRUE(js::validate(surviving, make_document(Json::object({{"role", "admin"}})).root()).ok());
  EXPECT_FALSE(js::validate(surviving, make_document(Json::object({})).root()).ok());
}

TEST(OascppSchemaSession, default_value_looks_through_composition_and_refs) {
  const auto child_ref = Json::object({{"$ref", "#/$defs/Recursive"}});
  const auto recursive_def = Json::object({{"type", "object"}, {"properties", Json::object({{"child", child_ref}})}});
  const auto doc = make_document(Json::object({
      {"$defs", Json::object({
                    {"Port", Json::object({{"type", "integer"}, {"default", 8080}})},
                    {"Recursive", recursive_def},
                })},
      {"type", "object"},
      {"properties", Json::object({
                         {"host", Json::object({{"allOf", Json::array({
                                                              Json::object({{"type", "string"}}),
                                                              Json::object({{"default", "localhost"}}),
                                                          })}})},
                         {"port", Json::object({{"$ref", "#/$defs/Port"}})},
                         {"retries", Json::object({{"anyOf", Json::array({
                                                                 Json::object({{"type", "integer"}, {"default", 3}}),
                                                                 Json::object({{"type", "null"}}),
                                                             })}})},
                         {"mode", Json::object({{"oneOf", Json::array({
                                                              Json::object({{"type", "string"}, {"default", "auto"}}),
                                                              Json::object({{"type", "integer"}}),
                                                          })}})},
                         {"child", Json::object({{"$ref", "#/$defs/Recursive"}})},
                     })},
  }));
  const auto compiled = js::compile_schema(doc);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::SchemaView root = compiled.value().root_view();
  ASSERT_TRUE(root.valid());
  EXPECT_EQ(root.property("host").default_value().as_string(), std::string_view("localhost"));
  EXPECT_EQ(root.property("port").default_value().as_integer(), 8080);
  EXPECT_EQ(root.property("retries").default_value().as_integer(), 3);
  EXPECT_EQ(root.property("mode").default_value().as_string(), std::string_view("auto"));
  // A recursive schema with no default terminates and reports none.
  EXPECT_FALSE(root.property("child").default_value().valid());
}

}  // namespace
