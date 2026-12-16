#include <gtest/gtest.h>

#include <cstddef>
#include <glm/glm.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/binding/ext/glm.hpp>
#include <oascpp/schema/compiler.hpp>
#include <optional>

#include "allocation_counter.hpp"
#include "json_dsl.hpp"

using oascpp_test::Json;
using oascpp_test::make_document;

namespace binding_glm_test {

using GlmProjection = glm::mat<2, 3, int>;
using GlmView = glm::mat<3, 2, int>;
using GlmTransform = glm::mat<3, 3, int>;

struct GlmModel {
  glm::vec3 position;
  glm::ivec2 indices;
  glm::dvec4 weights;
  GlmProjection projection;
  GlmView view;
  GlmTransform transform;
};

struct GlmLayoutModel {
  GlmProjection projection;
};

struct GlmSchemaModel {
  glm::vec3 position;
  GlmProjection projection;
  GlmView view;
  std::optional<glm::vec2> offset;
};

}  // namespace binding_glm_test

OASCPP_STATIC_BIND(binding_glm_test::GlmModel, oascpp::static_field("position", &binding_glm_test::GlmModel::position),
                   oascpp::static_field("indices", &binding_glm_test::GlmModel::indices),
                   oascpp::static_field("weights", &binding_glm_test::GlmModel::weights),
                   oascpp::static_field("projection", &binding_glm_test::GlmModel::projection),
                   oascpp::static_field("view", &binding_glm_test::GlmModel::view),
                   oascpp::static_field("transform", &binding_glm_test::GlmModel::transform));

OASCPP_STATIC_BIND(binding_glm_test::GlmLayoutModel,
                   oascpp::static_field("projection", &binding_glm_test::GlmLayoutModel::projection));

OASCPP_STATIC_BIND(binding_glm_test::GlmSchemaModel,
                   oascpp::static_field("position", &binding_glm_test::GlmSchemaModel::position),
                   oascpp::static_field("projection", &binding_glm_test::GlmSchemaModel::projection),
                   oascpp::static_field("view", &binding_glm_test::GlmSchemaModel::view),
                   oascpp::static_field("offset", &binding_glm_test::GlmSchemaModel::offset));

namespace {

using namespace binding_glm_test;

static_assert(oascpp::detail::has_binding_value_codec<glm::vec3>);
static_assert(oascpp::detail::has_binding_value_codec<glm::ivec2>);
static_assert(oascpp::detail::has_binding_value_codec<GlmProjection>);
static_assert(oascpp::detail::has_binding_value_codec<GlmView>);
static_assert(oascpp::detail::has_binding_value_codec<glm::dmat4>);
static_assert(oascpp::detail::is_inline_binding_value<GlmProjection>);
static_assert(oascpp::detail::is_inline_binding_value<glm::dmat4>);
static_assert(!oascpp::detail::needs_child_schema<glm::vec3>);

std::size_t decode_context_allocation_baseline() {
  oascpp_test::AllocationTrackingScope scope;
  oascpp::detail::DecodeContext context;
  static_cast<void>(context);
  return scope.allocations();
}

oascpp::Bindings make_model_bindings() {
  oascpp::Bindings bindings;
  const auto bound = bindings.bind<GlmModel>(
      oascpp::field("position", &GlmModel::position), oascpp::field("indices", &GlmModel::indices),
      oascpp::field("weights", &GlmModel::weights), oascpp::field("projection", &GlmModel::projection),
      oascpp::field("view", &GlmModel::view), oascpp::field("transform", &GlmModel::transform));
  EXPECT_TRUE(bound.has_value());
  return bindings;
}

oascpp::ParsedDocument make_valid_model_document() {
  return make_document(Json::object({
      {"position", Json::array({1.5, 2.5, -3.5})},
      {"indices", Json::array({7, 9})},
      {"weights", Json::array({0.1, 0.2, 0.3, 0.4})},
      {"projection", Json::array({Json::array({1, 2}), Json::array({3, 4}), Json::array({5, 6})})},
      {"view", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6})})},
      {"transform", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6}), Json::array({7, 8, 9})})},
  }));
}

void expect_projection(const GlmProjection& projection) {
  EXPECT_EQ(projection[0][0], 1);
  EXPECT_EQ(projection[0][1], 3);
  EXPECT_EQ(projection[0][2], 5);
  EXPECT_EQ(projection[1][0], 2);
  EXPECT_EQ(projection[1][1], 4);
  EXPECT_EQ(projection[1][2], 6);
}

void expect_valid_model(const GlmModel& model) {
  EXPECT_FLOAT_EQ(model.position[0], 1.5F);
  EXPECT_FLOAT_EQ(model.position[1], 2.5F);
  EXPECT_FLOAT_EQ(model.position[2], -3.5F);
  EXPECT_EQ(model.indices[0], 7);
  EXPECT_EQ(model.indices[1], 9);
  EXPECT_DOUBLE_EQ(model.weights[0], 0.1);
  EXPECT_DOUBLE_EQ(model.weights[1], 0.2);
  EXPECT_DOUBLE_EQ(model.weights[2], 0.3);
  EXPECT_DOUBLE_EQ(model.weights[3], 0.4);
  expect_projection(model.projection);
  EXPECT_EQ(model.view[0][0], 1);
  EXPECT_EQ(model.view[0][1], 4);
  EXPECT_EQ(model.view[1][0], 2);
  EXPECT_EQ(model.view[1][1], 5);
  EXPECT_EQ(model.view[2][0], 3);
  EXPECT_EQ(model.view[2][1], 6);
  EXPECT_EQ(model.transform[0][0], 1);
  EXPECT_EQ(model.transform[0][2], 7);
  EXPECT_EQ(model.transform[1][1], 5);
  EXPECT_EQ(model.transform[2][0], 3);
  EXPECT_EQ(model.transform[2][2], 9);
}

TEST(BindingGlm, compile_time_codecs_decode_vectors_and_matrices) {
  const auto document = make_valid_model_document();

  const auto compiled = oascpp::decode<GlmModel>(document.root());
  ASSERT_TRUE(compiled.has_value());
  expect_valid_model(compiled.value());

  const auto bindings = make_model_bindings();
  ASSERT_TRUE(bindings.verify<GlmModel>().has_value());
  const auto runtime = bindings.decode<GlmModel>(document.root());
  ASSERT_TRUE(runtime.has_value());
  expect_valid_model(runtime.value());
}

TEST(BindingGlm, runtime_registration_can_override_matrix_layout) {
  const auto row_document = make_document(Json::object({
      {"projection", Json::array({1, 2, 3, 4, 5, 6})},
  }));

  oascpp::Bindings row_bindings;
  ASSERT_TRUE(row_bindings.bind<GlmLayoutModel>(oascpp::field("projection", &GlmLayoutModel::projection)).has_value());
  const auto row_bound = row_bindings.bind_fixed_matrix<GlmProjection, int, 3, 2>(
      oascpp::FixedMatrixEncoding::flat_row_major, [](const auto& values, GlmProjection& output) {
        for (glm::length_t row = 0; row < 3; ++row) {
          for (glm::length_t col = 0; col < 2; ++col) {
            output[col][row] = values[static_cast<std::size_t>(row) * 2U + static_cast<std::size_t>(col)];
          }
        }
      });
  ASSERT_TRUE(row_bound.has_value());
  ASSERT_TRUE(row_bindings.verify<GlmLayoutModel>().has_value());

  const auto row_decoded = row_bindings.decode<GlmLayoutModel>(row_document.root());
  ASSERT_TRUE(row_decoded.has_value());
  expect_projection(row_decoded.value().projection);

  const auto col_document = make_document(Json::object({
      {"projection", Json::array({1, 2, 3, 4, 5, 6})},
  }));
  oascpp::Bindings col_bindings;
  ASSERT_TRUE(col_bindings.bind<GlmLayoutModel>(oascpp::field("projection", &GlmLayoutModel::projection)).has_value());
  const auto col_bound = col_bindings.bind_fixed_matrix<GlmProjection, int, 3, 2>(
      oascpp::FixedMatrixEncoding::flat_column_major, [](const auto& values, GlmProjection& output) {
        for (glm::length_t row = 0; row < 3; ++row) {
          for (glm::length_t col = 0; col < 2; ++col) {
            output[col][row] = values[static_cast<std::size_t>(row) * 2U + static_cast<std::size_t>(col)];
          }
        }
      });
  ASSERT_TRUE(col_bound.has_value());
  const auto col_decoded = col_bindings.decode<GlmLayoutModel>(col_document.root());
  ASSERT_TRUE(col_decoded.has_value());
  EXPECT_EQ(col_decoded.value().projection[0][0], 1);
  EXPECT_EQ(col_decoded.value().projection[0][1], 2);
  EXPECT_EQ(col_decoded.value().projection[0][2], 3);
  EXPECT_EQ(col_decoded.value().projection[1][0], 4);
  EXPECT_EQ(col_decoded.value().projection[1][1], 5);
  EXPECT_EQ(col_decoded.value().projection[1][2], 6);

  const auto nested_document = make_document(Json::object({
      {"projection", Json::array({Json::array({1, 2}), Json::array({3, 4}), Json::array({5, 6})})},
  }));
  const auto compiled = oascpp::decode<GlmLayoutModel>(nested_document.root());
  ASSERT_TRUE(compiled.has_value());
  expect_projection(compiled.value().projection);
}

TEST(BindingGlm, schema_defaults_fill_nested_glm_fields) {
  const auto schema_document = make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"position", Json::object({{"type", "array"}, {"default", Json::array({1.0, 2.0, 3.0})}})},
           {"projection",
            Json::object({{"type", "array"},
                          {"default", Json::array({Json::array({1, 2}), Json::array({3, 4}), Json::array({5, 6})})}})},
           {"view", Json::object({{"type", "array"},
                                  {"default", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6})})}})},
           {"offset", Json::object({{"type", "array"}})},
       })},
  }));
  const auto compiled_schema = oascpp::schema::compile_schema(schema_document);
  ASSERT_TRUE(compiled_schema.has_value());

  const auto input = make_document(Json::object({}));
  const auto decoded =
      oascpp::decode<GlmSchemaModel>(input.root(), compiled_schema.value(), compiled_schema.value().root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_FLOAT_EQ(decoded.value().position[0], 1.0F);
  EXPECT_FLOAT_EQ(decoded.value().position[2], 3.0F);
  expect_projection(decoded.value().projection);
  EXPECT_EQ(decoded.value().view[0][0], 1);
  EXPECT_EQ(decoded.value().view[2][1], 6);
  EXPECT_FALSE(decoded.value().offset.has_value());

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<GlmSchemaModel>(oascpp::field("position", &GlmSchemaModel::position),
                                        oascpp::field("projection", &GlmSchemaModel::projection),
                                        oascpp::field("view", &GlmSchemaModel::view),
                                        oascpp::field("offset", &GlmSchemaModel::offset))
                  .has_value());
  const auto runtime =
      bindings.decode<GlmSchemaModel>(input.root(), compiled_schema.value(), compiled_schema.value().root());
  ASSERT_TRUE(runtime.has_value());
  expect_projection(runtime.value().projection);
  EXPECT_FALSE(runtime.value().offset.has_value());

  const auto offset_document = make_document(Json::object({
      {"position", Json::array({1.0, 2.0, 3.0})},
      {"projection", Json::array({Json::array({1, 2}), Json::array({3, 4}), Json::array({5, 6})})},
      {"view", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6})})},
      {"offset", Json::array({9.0, 8.0})},
  }));
  const auto with_offset = oascpp::decode<GlmSchemaModel>(offset_document.root());
  ASSERT_TRUE(with_offset.has_value());
  ASSERT_TRUE(with_offset.value().offset.has_value());
  EXPECT_FLOAT_EQ((*with_offset.value().offset)[0], 9.0F);
  EXPECT_FLOAT_EQ((*with_offset.value().offset)[1], 8.0F);
}

TEST(BindingGlm, invalid_shapes_and_elements_report_paths) {
  const auto document = make_document(Json::object({
      {"position", Json::array({1.0, "bad", 3.0})},
      {"indices", Json::array({7})},
      {"weights", Json::array({0.1, 0.2, 0.3})},
      {"projection", Json::array({Json::array({1, 2}), 3, Json::array({5, 6})})},
      {"view", Json::array({Json::array({1, 2, 3}), Json::array({4, "bad", 6})})},
      {"transform", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6}), Json::array({7, 8})})},
  }));

  const auto compiled = oascpp::decode<GlmModel>(document.root());
  ASSERT_FALSE(compiled.has_value());
  const auto& errors = compiled.diagnostics().errors();
  ASSERT_EQ(errors.size(), 6u);
  EXPECT_EQ(errors[0].instance_path.to_string(), "/position/1");
  EXPECT_EQ(errors[0].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/indices");
  EXPECT_EQ(errors[1].code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[2].instance_path.to_string(), "/weights");
  EXPECT_EQ(errors[2].code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[3].instance_path.to_string(), "/projection/1");
  EXPECT_EQ(errors[3].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[4].instance_path.to_string(), "/view/1/1");
  EXPECT_EQ(errors[4].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[5].instance_path.to_string(), "/transform/2");
  EXPECT_EQ(errors[5].code, oascpp::CoreError::invalid_value);

  const auto bindings = make_model_bindings();
  const auto runtime = bindings.decode<GlmModel>(document.root());
  ASSERT_FALSE(runtime.has_value());
  const auto& runtime_errors = runtime.diagnostics().errors();
  ASSERT_EQ(runtime_errors.size(), errors.size());
  for (std::size_t index = 0; index < errors.size(); ++index) {
    EXPECT_EQ(runtime_errors[index].instance_path.to_string(), errors[index].instance_path.to_string());
    EXPECT_EQ(runtime_errors[index].code, errors[index].code);
  }
}

TEST(BindingGlm, successful_decode_does_not_allocate_beyond_context_baseline) {
  if (!oascpp_test::allocation_tracking_available) {
    GTEST_SKIP() << "global allocation tracking is unavailable under AddressSanitizer";
  }
  const auto document = make_valid_model_document();
  const auto bindings = make_model_bindings();
  const std::size_t baseline = decode_context_allocation_baseline();

  std::size_t runtime_allocations = 0;
  std::optional<oascpp::DecodeResult<GlmModel>> runtime;
  {
    oascpp_test::AllocationTrackingScope scope;
    runtime.emplace(bindings.decode<GlmModel>(document.root()));
    runtime_allocations = scope.allocations();
  }
  EXPECT_EQ(runtime_allocations, baseline);
  ASSERT_TRUE(runtime.has_value());
  ASSERT_TRUE(runtime->has_value());

  std::size_t static_allocations = 0;
  std::optional<oascpp::DecodeResult<GlmModel>> compiled;
  {
    oascpp_test::AllocationTrackingScope scope;
    compiled.emplace(oascpp::decode<GlmModel>(document.root()));
    static_allocations = scope.allocations();
  }
  EXPECT_EQ(static_allocations, baseline);
  ASSERT_TRUE(compiled.has_value());
  ASSERT_TRUE(compiled->has_value());
}

}  // namespace
