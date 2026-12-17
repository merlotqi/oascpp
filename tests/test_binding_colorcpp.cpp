#include <gtest/gtest.h>

#include <colorcpp/core/core.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/binding/ext/colorcpp.hpp>
#include <oascpp/schema/compiler.hpp>
#include <optional>

#include "json_dsl.hpp"

using oascpp_test::Json;
using oascpp_test::make_document;

namespace binding_colorcpp_test {

struct ColorModel {
  colorcpp::core::rgba8_t accent;
  colorcpp::core::rgbf_t glow;
  std::optional<colorcpp::core::hsl_float_t> tint;
};

}  // namespace binding_colorcpp_test

OASCPP_STATIC_BIND(binding_colorcpp_test::ColorModel,
                   oascpp::static_field("accent", &binding_colorcpp_test::ColorModel::accent),
                   oascpp::static_field("glow", &binding_colorcpp_test::ColorModel::glow),
                   oascpp::static_field("tint", &binding_colorcpp_test::ColorModel::tint));

namespace {

using namespace binding_colorcpp_test;

static_assert(oascpp::detail::has_binding_value_codec<colorcpp::core::rgba8_t>);
static_assert(oascpp::detail::has_binding_value_codec<colorcpp::core::rgbf_t>);
static_assert(oascpp::detail::has_binding_value_codec<colorcpp::core::hsl_float_t>);
static_assert(oascpp::detail::has_binding_value_codec<colorcpp::core::oklch_t>);
static_assert(oascpp::detail::is_inline_binding_value<colorcpp::core::rgba8_t>);
static_assert(!oascpp::detail::needs_child_schema<colorcpp::core::rgba8_t>);

TEST(BindingColorcpp, css_strings_and_channel_arrays_decode_in_static_and_runtime_paths) {
  const auto document = make_document(Json::object({
      {"accent", "#3366CC"},
      {"glow", Json::array({0.25, 0.5, 0.75})},
      {"tint", "hsl(120, 100%, 50%)"},
  }));

  const auto compiled = oascpp::decode<ColorModel>(document.root());
  ASSERT_TRUE(compiled.has_value()) << compiled.diagnostics().summary();
  EXPECT_EQ(static_cast<int>(compiled.value().accent.r()), 0x33);
  EXPECT_EQ(static_cast<int>(compiled.value().accent.g()), 0x66);
  EXPECT_EQ(static_cast<int>(compiled.value().accent.b()), 0xCC);
  EXPECT_EQ(static_cast<int>(compiled.value().accent.a()), 0xFF);
  EXPECT_FLOAT_EQ(compiled.value().glow.r(), 0.25F);
  EXPECT_FLOAT_EQ(compiled.value().glow.g(), 0.5F);
  EXPECT_FLOAT_EQ(compiled.value().glow.b(), 0.75F);
  ASSERT_TRUE(compiled.value().tint.has_value());
  EXPECT_NEAR(compiled.value().tint->h(), 120.0F, 1e-3F);
  EXPECT_NEAR(compiled.value().tint->s(), 1.0F, 1e-3F);
  EXPECT_NEAR(compiled.value().tint->l(), 0.5F, 1e-3F);

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<ColorModel>(oascpp::field("accent", &ColorModel::accent),
                                    oascpp::field("glow", &ColorModel::glow), oascpp::field("tint", &ColorModel::tint))
                  .has_value());
  ASSERT_TRUE(bindings.verify<ColorModel>().has_value());
  const auto runtime = bindings.decode<ColorModel>(document.root());
  ASSERT_TRUE(runtime.has_value()) << runtime.diagnostics().summary();
  EXPECT_EQ(static_cast<int>(runtime.value().accent.r()), 0x33);
  EXPECT_EQ(static_cast<int>(runtime.value().accent.g()), 0x66);
  EXPECT_FLOAT_EQ(runtime.value().glow.b(), 0.75F);
  ASSERT_TRUE(runtime.value().tint.has_value());
  EXPECT_NEAR(runtime.value().tint->h(), 120.0F, 1e-3F);
}

TEST(BindingColorcpp, schema_defaults_fill_missing_color_fields) {
  const auto schema_document = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"accent", Json::object({{"type", "string"}, {"default", "#FF0000"}})},
                         {"glow", Json::object({{"type", "array"}, {"default", Json::array({1.0, 0.0, 0.0})}})},
                         {"tint", Json::object({{"type", "string"}})},
                     })},
  }));
  const auto compiled_schema = oascpp::schema::compile_schema(schema_document);
  ASSERT_TRUE(compiled_schema.has_value());

  const auto input = make_document(Json::object({}));
  const auto decoded =
      oascpp::decode<ColorModel>(input.root(), compiled_schema.value(), compiled_schema.value().root());
  ASSERT_TRUE(decoded.has_value()) << decoded.diagnostics().summary();
  EXPECT_EQ(static_cast<int>(decoded.value().accent.r()), 0xFF);
  EXPECT_EQ(static_cast<int>(decoded.value().accent.g()), 0x00);
  EXPECT_EQ(static_cast<int>(decoded.value().accent.b()), 0x00);
  EXPECT_EQ(static_cast<int>(decoded.value().accent.a()), 0xFF);
  EXPECT_FLOAT_EQ(decoded.value().glow.r(), 1.0F);
  EXPECT_FLOAT_EQ(decoded.value().glow.g(), 0.0F);
  EXPECT_FALSE(decoded.value().tint.has_value());
}

TEST(BindingColorcpp, invalid_strings_shapes_and_types_report_paths) {
  const auto bad_string = make_document(Json::object({
      {"accent", "#12345"},
      {"glow", Json::array({0.1, 0.2, 0.3})},
  }));
  const auto string_result = oascpp::decode<ColorModel>(bad_string.root());
  ASSERT_FALSE(string_result.has_value());
  ASSERT_EQ(string_result.diagnostics().errors().size(), 1u);
  EXPECT_EQ(string_result.diagnostics().errors()[0].instance_path.to_string(), "/accent");
  EXPECT_EQ(string_result.diagnostics().errors()[0].code, oascpp::CoreError::invalid_value);

  const auto bad_shape = make_document(Json::object({
      {"accent", "#112233"},
      {"glow", Json::array({0.1, 0.2})},
  }));
  const auto shape_result = oascpp::decode<ColorModel>(bad_shape.root());
  ASSERT_FALSE(shape_result.has_value());
  ASSERT_EQ(shape_result.diagnostics().errors().size(), 1u);
  EXPECT_EQ(shape_result.diagnostics().errors()[0].instance_path.to_string(), "/glow");
  EXPECT_EQ(shape_result.diagnostics().errors()[0].code, oascpp::CoreError::invalid_value);

  const auto bad_type = make_document(Json::object({
      {"accent", 123},
      {"glow", Json::array({0.1, 0.2, 0.3})},
  }));
  const auto type_result = oascpp::decode<ColorModel>(bad_type.root());
  ASSERT_FALSE(type_result.has_value());
  ASSERT_EQ(type_result.diagnostics().errors().size(), 1u);
  EXPECT_EQ(type_result.diagnostics().errors()[0].instance_path.to_string(), "/accent");
  EXPECT_EQ(type_result.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(BindingColorcpp, color_values_decode_directly_without_registration) {
  const auto string_document = make_document(Json("#00FF00"));
  const auto from_string = oascpp::decode<colorcpp::core::rgba8_t>(string_document.root());
  ASSERT_TRUE(from_string.has_value()) << from_string.diagnostics().summary();
  EXPECT_EQ(static_cast<int>(from_string.value().r()), 0x00);
  EXPECT_EQ(static_cast<int>(from_string.value().g()), 0xFF);
  EXPECT_EQ(static_cast<int>(from_string.value().b()), 0x00);
  EXPECT_EQ(static_cast<int>(from_string.value().a()), 0xFF);

  const auto array_document = make_document(Json::array({51, 102, 204, 128}));
  const auto from_array = oascpp::decode<colorcpp::core::rgba8_t>(array_document.root());
  ASSERT_TRUE(from_array.has_value()) << from_array.diagnostics().summary();
  EXPECT_EQ(static_cast<int>(from_array.value().r()), 51);
  EXPECT_EQ(static_cast<int>(from_array.value().g()), 102);
  EXPECT_EQ(static_cast<int>(from_array.value().b()), 204);
  EXPECT_EQ(static_cast<int>(from_array.value().a()), 128);
}

}  // namespace
