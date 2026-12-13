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
      return std::make_shared<const oascpp::ParsedDocument>(make_document(Json::object({{"type", "string"}})));
    }
    return oascpp::Error{oascpp::schema::SchemaError::unresolved_reference, "not found"};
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

TEST(Oascpp202012, format_is_annotation_by_default_and_asserts_when_enabled) {
  const auto doc = make_document(Json::object({{"type", "string"}, {"format", "email"}}));
  const auto schema = js::Schema::compile(doc);
  ASSERT_TRUE(schema.has_value());

  const auto bad_email = make_document(Json("not-an-email"));
  EXPECT_TRUE(schema.value().validate(bad_email.root()).ok());

  js::ValidationOptions assert_opts;
  assert_opts.format_assertion = true;
  EXPECT_FALSE(schema.value().validate(bad_email.root(), assert_opts).complete());

  assert_opts.format_checker = [](std::string_view fmt, std::string_view val) {
    return fmt == "email" && val.find('@') != std::string_view::npos;
  };
  EXPECT_FALSE(schema.value().validate(bad_email.root(), assert_opts).ok());
  EXPECT_TRUE(schema.value().validate(make_document(Json("a@b.com")).root(), assert_opts).ok());
}

TEST(Oascpp202012, rejects_unknown_required_vocabulary_in_meta_schema) {
  js::SchemaRegistry registry;
  auto meta = std::make_shared<oascpp::ParsedDocument>(make_document(Json::object({
      {"$id", "https://example.com/custom-meta"},
      {"$vocabulary", Json::object({
                          {"https://json-schema.org/draft/2020-12/vocab/core", true},
                          {"https://example.com/vocab/unknown", true},
                      })},
  })));
  ASSERT_TRUE(registry.add("https://example.com/custom-meta", meta).has_value());

  js::CompileOptions opts;
  opts.dialect = js::Dialect::auto_detect;
  opts.registry = &registry;
  const auto root = make_document(Json::object({
      {"$schema", "https://example.com/custom-meta"},
      {"type", "string"},
  }));
  const auto compiled = js::Schema::compile(root, opts);
  EXPECT_FALSE(compiled.has_value());
  EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::unsupported_dialect);
}

TEST(Oascpp202012, multiple_of_handles_small_decimals_and_large_doubles) {
  const auto dec_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 0.0001}})));
  ASSERT_TRUE(dec_schema.has_value());
  EXPECT_TRUE(dec_schema.value().validate(make_document(Json(0.0075)).root()).ok());
  EXPECT_FALSE(dec_schema.value().validate(make_document(Json(0.00751)).root()).ok());

  const auto big_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 0.123456789}})));
  ASSERT_TRUE(big_schema.has_value());
  EXPECT_FALSE(big_schema.value().validate(make_document(Json(1e308)).root()).ok());

  // An overflowing quotient must not turn a genuine multiple into a failure.
  const auto half_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 0.5}})));
  ASSERT_TRUE(half_schema.has_value());
  EXPECT_TRUE(half_schema.value().validate(make_document(Json(1e308)).root()).ok());

  // Large reals paired with small integer divisors must not pass via scaled
  // quotient tolerance (1e16 % 3 == 1, 1e20 % 7 == 2).
  const auto three_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 3}})));
  ASSERT_TRUE(three_schema.has_value());
  EXPECT_FALSE(three_schema.value().validate(make_document(Json(1e16)).root()).ok());
  EXPECT_TRUE(three_schema.value().validate(make_document(Json(3e16)).root()).ok());

  const auto seven_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 7}})));
  ASSERT_TRUE(seven_schema.has_value());
  EXPECT_FALSE(seven_schema.value().validate(make_document(Json(1e20)).root()).ok());
  EXPECT_TRUE(seven_schema.value().validate(make_document(Json(7e15)).root()).ok());

  // Large integers paired with tiny unit-fraction divisors (conformance suite:
  // "small multiple of large integer" -> 12391239123 multipleOf 1e-8).
  const auto tiny_schema = js::Schema::compile(make_document(Json::object({{"multipleOf", 1e-8}})));
  ASSERT_TRUE(tiny_schema.has_value());
  EXPECT_TRUE(tiny_schema.value().validate(make_document(Json(12391239123LL)).root()).ok());
}

TEST(Oascpp202012, unique_items_scales_linearly_and_preserves_json_equality) {
  const auto schema = js::Schema::compile(make_document(Json::object({{"type", "array"}, {"uniqueItems", true}})));
  ASSERT_TRUE(schema.has_value());

  // 20,000 distinct items must validate quickly (O(n), not O(n^2)).
  {
    oascpp::DocumentBuilder builder;
    const auto arr = builder.make_array();
    for (std::int64_t i = 0; i < 20000; ++i) {
      builder.append(arr, builder.make_integer(i));
    }
    const oascpp::ParsedDocument doc = builder.finish();
    EXPECT_TRUE(schema.value().validate(doc.root()).ok());
  }

  // Cross-type numeric equality (1 == 1.0) in a large array must be caught.
  {
    oascpp::DocumentBuilder builder;
    const auto arr = builder.make_array();
    for (std::int64_t i = 0; i < 20000; ++i) {
      builder.append(arr, builder.make_integer(i));
    }
    builder.append(arr, builder.make_real(1.0));
    const oascpp::ParsedDocument doc = builder.finish();
    EXPECT_FALSE(schema.value().validate(doc.root()).ok());
  }

  // Member-order-independent object equality + numeric equivalence in a large array.
  {
    oascpp::DocumentBuilder builder;
    const auto arr = builder.make_array();
    for (std::int64_t i = 0; i < 100; ++i) {
      const auto obj = builder.make_object();
      builder.append_member(obj, "a", builder.make_integer(i));
      builder.append_member(obj, "b", builder.make_integer(i * 2));
      builder.append(arr, obj);
    }
    const oascpp::ParsedDocument unique_doc = builder.finish();
    EXPECT_TRUE(schema.value().validate(unique_doc.root()).ok());
  }
  {
    oascpp::DocumentBuilder builder;
    const auto arr = builder.make_array();
    for (std::int64_t i = 0; i < 100; ++i) {
      const auto obj = builder.make_object();
      builder.append_member(obj, "a", builder.make_integer(i));
      builder.append_member(obj, "b", builder.make_integer(i * 2));
      builder.append(arr, obj);
    }
    const auto dup = builder.make_object();
    builder.append_member(dup, "b", builder.make_real(10.0));
    builder.append_member(dup, "a", builder.make_real(5.0));
    builder.append(arr, dup);
    const oascpp::ParsedDocument dup_doc = builder.finish();
    EXPECT_FALSE(schema.value().validate(dup_doc.root()).ok());
  }
}

TEST(Oascpp202012, rejects_invalid_id_fragment_and_anchor_syntax) {
  // 2020-12 §8.2.1: $id must not contain a non-empty fragment.
  {
    const auto compiled = js::Schema::compile(
        make_document(Json::object({{"$id", "https://example.com/root#frag"}, {"type", "string"}})));
    EXPECT_FALSE(compiled.has_value());
    EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::schema_invalid);
  }
  {
    const auto compiled = js::Schema::compile(make_document(Json::object({{"$id", "#frag"}, {"type", "string"}})));
    EXPECT_FALSE(compiled.has_value());
    EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::schema_invalid);
  }
  // Empty trailing '#' is permitted by §8.2.1.
  {
    const auto compiled =
        js::Schema::compile(make_document(Json::object({{"$id", "https://example.com/root#"}, {"type", "string"}})));
    EXPECT_TRUE(compiled.has_value());
  }

  // 2020-12 §8.2.2: $anchor and $dynamicAnchor must match ^[A-Za-z_][A-Za-z0-9._-]*$.
  {
    const auto compiled =
        js::Schema::compile(make_document(Json::object({{"$anchor", "bad anchor!"}, {"type", "string"}})));
    EXPECT_FALSE(compiled.has_value());
    EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::schema_invalid);
  }
  {
    const auto compiled = js::Schema::compile(make_document(Json::object({{"$anchor", "1bad"}, {"type", "string"}})));
    EXPECT_FALSE(compiled.has_value());
    EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::schema_invalid);
  }
  {
    const auto compiled =
        js::Schema::compile(make_document(Json::object({{"$dynamicAnchor", "1bad"}, {"type", "string"}})));
    EXPECT_FALSE(compiled.has_value());
    EXPECT_EQ(compiled.error().code, oascpp::schema::SchemaError::schema_invalid);
  }
  {
    const auto compiled = js::Schema::compile(make_document(
        Json::object({{"$anchor", "_valid.anchor-1"}, {"$dynamicAnchor", "Valid_2"}, {"type", "string"}})));
    EXPECT_TRUE(compiled.has_value());
  }
}

}  // namespace
