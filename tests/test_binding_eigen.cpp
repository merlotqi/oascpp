#include <gtest/gtest.h>

#include <Eigen/Core>
#include <Eigen/SparseCore>
#include <cstddef>
#include <oascpp/binding.hpp>
#include <oascpp/binding/ext/eigen.hpp>
#include <oascpp/schema/compiler.hpp>
#include <optional>

#include "allocation_counter.hpp"
#include "json_dsl.hpp"

using oascpp_test::Json;
using oascpp_test::make_document;

namespace binding_eigen_test {

using EigenArray23 = Eigen::Array<int, 2, 3>;
using EigenColMajor = Eigen::Matrix<int, 2, 3, Eigen::ColMajor>;
using EigenRowMajor = Eigen::Matrix<int, 2, 3, Eigen::RowMajor>;

struct EigenModel {
  Eigen::Vector3f position;
  Eigen::RowVector2d weights;
  EigenRowMajor row_major;
  EigenColMajor col_major;
  Eigen::Array<float, 2, 2> gains;
  Eigen::Matrix<int, 1, 1> scalar;
};

struct EigenLayoutModel {
  EigenRowMajor row;
  EigenColMajor col;
};

struct EigenSchemaModel {
  Eigen::Vector3f position;
  Eigen::Matrix2i transform;
  Eigen::Array<float, 2, 2> gains;
  std::optional<Eigen::Vector2i> offset;
};

}  // namespace binding_eigen_test

OASCPP_STATIC_BIND(binding_eigen_test::EigenModel,
                   oascpp::static_field("position", &binding_eigen_test::EigenModel::position),
                   oascpp::static_field("weights", &binding_eigen_test::EigenModel::weights),
                   oascpp::static_field("row_major", &binding_eigen_test::EigenModel::row_major),
                   oascpp::static_field("col_major", &binding_eigen_test::EigenModel::col_major),
                   oascpp::static_field("gains", &binding_eigen_test::EigenModel::gains),
                   oascpp::static_field("scalar", &binding_eigen_test::EigenModel::scalar));

OASCPP_STATIC_BIND(binding_eigen_test::EigenLayoutModel,
                   oascpp::static_field("row", &binding_eigen_test::EigenLayoutModel::row),
                   oascpp::static_field("col", &binding_eigen_test::EigenLayoutModel::col));

OASCPP_STATIC_BIND(binding_eigen_test::EigenSchemaModel,
                   oascpp::static_field("position", &binding_eigen_test::EigenSchemaModel::position),
                   oascpp::static_field("transform", &binding_eigen_test::EigenSchemaModel::transform),
                   oascpp::static_field("gains", &binding_eigen_test::EigenSchemaModel::gains),
                   oascpp::static_field("offset", &binding_eigen_test::EigenSchemaModel::offset));

namespace {

using namespace binding_eigen_test;

using EigenExpression = decltype(Eigen::Matrix2f::Zero());

static_assert(oascpp::detail::has_binding_value_codec<Eigen::Vector3f>);
static_assert(oascpp::detail::has_binding_value_codec<Eigen::Matrix2i>);
static_assert(oascpp::detail::has_binding_value_codec<EigenArray23>);
static_assert(oascpp::detail::has_binding_value_codec<EigenRowMajor>);
static_assert(oascpp::detail::has_binding_value_codec<Eigen::Matrix<double, 32, 1>>);
static_assert(oascpp::detail::is_inline_binding_value<EigenRowMajor>);
static_assert(!oascpp::detail::needs_child_schema<Eigen::Vector3f>);

static_assert(!oascpp::detail::has_binding_value_codec<Eigen::MatrixXf>);
static_assert(!oascpp::detail::has_binding_value_codec<Eigen::ArrayXf>);
static_assert(!oascpp::detail::has_binding_value_codec<Eigen::Map<Eigen::Vector3f>>);
static_assert(!oascpp::detail::has_binding_value_codec<Eigen::Ref<Eigen::Vector3f>>);
static_assert(!oascpp::detail::has_binding_value_codec<EigenExpression>);
static_assert(!oascpp::detail::has_binding_value_codec<Eigen::SparseMatrix<float>>);
static_assert(!oascpp::detail::has_binding_value_codec<Eigen::Matrix<double, 6, 6>>);

std::size_t decode_context_allocation_baseline() {
  oascpp_test::AllocationTrackingScope scope;
  oascpp::detail::DecodeContext context;
  static_cast<void>(context);
  return scope.allocations();
}

oascpp::Bindings make_model_bindings() {
  oascpp::Bindings bindings;
  const auto bound = bindings.bind<EigenModel>(
      oascpp::field("position", &EigenModel::position), oascpp::field("weights", &EigenModel::weights),
      oascpp::field("row_major", &EigenModel::row_major), oascpp::field("col_major", &EigenModel::col_major),
      oascpp::field("gains", &EigenModel::gains), oascpp::field("scalar", &EigenModel::scalar));
  EXPECT_TRUE(bound.has_value());
  return bindings;
}

oascpp::ParsedDocument make_valid_model_document() {
  return make_document(Json::object({
      {"position", Json::array({1.5, 2.5, -3.5})},
      {"weights", Json::array({0.25, 0.75})},
      {"row_major", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6})})},
      {"col_major", Json::array({Json::array({7, 8, 9}), Json::array({10, 11, 12})})},
      {"gains", Json::array({Json::array({0.5, 1.5}), Json::array({2.5, 3.5})})},
      {"scalar", Json::array({9})},
  }));
}

void expect_valid_model(const EigenModel& model) {
  EXPECT_FLOAT_EQ(model.position(0), 1.5F);
  EXPECT_FLOAT_EQ(model.position(1), 2.5F);
  EXPECT_FLOAT_EQ(model.position(2), -3.5F);
  EXPECT_DOUBLE_EQ(model.weights(0), 0.25);
  EXPECT_DOUBLE_EQ(model.weights(1), 0.75);
  EXPECT_EQ(model.row_major(0, 0), 1);
  EXPECT_EQ(model.row_major(0, 1), 2);
  EXPECT_EQ(model.row_major(0, 2), 3);
  EXPECT_EQ(model.row_major(1, 0), 4);
  EXPECT_EQ(model.row_major(1, 1), 5);
  EXPECT_EQ(model.row_major(1, 2), 6);
  EXPECT_EQ(model.col_major(0, 0), 7);
  EXPECT_EQ(model.col_major(0, 1), 8);
  EXPECT_EQ(model.col_major(0, 2), 9);
  EXPECT_EQ(model.col_major(1, 0), 10);
  EXPECT_EQ(model.col_major(1, 1), 11);
  EXPECT_EQ(model.col_major(1, 2), 12);
  EXPECT_FLOAT_EQ(model.gains(0, 0), 0.5F);
  EXPECT_FLOAT_EQ(model.gains(0, 1), 1.5F);
  EXPECT_FLOAT_EQ(model.gains(1, 0), 2.5F);
  EXPECT_FLOAT_EQ(model.gains(1, 1), 3.5F);
  EXPECT_EQ(model.scalar(0, 0), 9);
}

TEST(BindingEigen, compile_time_codecs_decode_vectors_matrices_and_arrays) {
  const auto document = make_valid_model_document();

  const auto compiled = oascpp::decode<EigenModel>(document.root());
  ASSERT_TRUE(compiled.has_value()) << compiled.diagnostics().summary();
  expect_valid_model(compiled.value());

  const oascpp::Bindings bindings = make_model_bindings();
  ASSERT_TRUE(bindings.verify<EigenModel>().has_value());
  const auto runtime = bindings.decode<EigenModel>(document.root());
  ASSERT_TRUE(runtime.has_value()) << runtime.diagnostics().summary();
  expect_valid_model(runtime.value());
}

TEST(BindingEigen, runtime_registration_can_override_matrix_layout) {
  const auto document = make_document(Json::object({
      {"row", Json::array({1, 2, 3, 4, 5, 6})},
      {"col", Json::array({1, 2, 3, 4, 5, 6})},
  }));

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<EigenLayoutModel>(oascpp::field("row", &EigenLayoutModel::row),
                                          oascpp::field("col", &EigenLayoutModel::col))
                  .has_value());
  const auto row_bound = bindings.bind_fixed_matrix<EigenRowMajor, int, 2, 3>(
      oascpp::FixedMatrixEncoding::flat_row_major, [](const auto& values, EigenRowMajor& output) {
        for (int row = 0; row < 2; ++row) {
          for (int col = 0; col < 3; ++col) {
            output(row, col) = values[static_cast<std::size_t>(row * 3 + col)];
          }
        }
      });
  ASSERT_TRUE(row_bound.has_value());
  const auto col_bound = bindings.bind_fixed_matrix<EigenColMajor, int, 2, 3>(
      oascpp::FixedMatrixEncoding::flat_column_major, [](const auto& values, EigenColMajor& output) {
        for (int row = 0; row < 2; ++row) {
          for (int col = 0; col < 3; ++col) {
            output(row, col) = values[static_cast<std::size_t>(row * 3 + col)];
          }
        }
      });
  ASSERT_TRUE(col_bound.has_value());
  ASSERT_TRUE(bindings.verify<EigenLayoutModel>().has_value());

  const auto decoded = bindings.decode<EigenLayoutModel>(document.root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded.value().row(0, 0), 1);
  EXPECT_EQ(decoded.value().row(0, 1), 2);
  EXPECT_EQ(decoded.value().row(0, 2), 3);
  EXPECT_EQ(decoded.value().row(1, 0), 4);
  EXPECT_EQ(decoded.value().row(1, 1), 5);
  EXPECT_EQ(decoded.value().row(1, 2), 6);
  EXPECT_EQ(decoded.value().col(0, 0), 1);
  EXPECT_EQ(decoded.value().col(0, 1), 3);
  EXPECT_EQ(decoded.value().col(0, 2), 5);
  EXPECT_EQ(decoded.value().col(1, 0), 2);
  EXPECT_EQ(decoded.value().col(1, 1), 4);
  EXPECT_EQ(decoded.value().col(1, 2), 6);

  const auto nested_document = make_document(Json::object({
      {"row", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6})})},
      {"col", Json::array({Json::array({7, 8, 9}), Json::array({10, 11, 12})})},
  }));
  const auto compiled = oascpp::decode<EigenLayoutModel>(nested_document.root());
  ASSERT_TRUE(compiled.has_value());
  EXPECT_EQ(compiled.value().row(1, 2), 6);
  EXPECT_EQ(compiled.value().col(1, 2), 12);
}

TEST(BindingEigen, schema_defaults_fill_nested_eigen_fields) {
  const auto schema_document = make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"position", Json::object({{"type", "array"}, {"default", Json::array({1.0, 2.0, 3.0})}})},
           {"transform",
            Json::object({{"type", "array"}, {"default", Json::array({Json::array({1, 2}), Json::array({3, 4})})}})},
           {"gains", Json::object({{"type", "array"},
                                   {"default", Json::array({Json::array({0.5, 1.0}), Json::array({1.5, 2.0})})}})},
           {"offset", Json::object({{"type", "array"}})},
       })},
  }));
  const auto compiled_schema = oascpp::schema::compile_schema(schema_document);
  ASSERT_TRUE(compiled_schema.has_value());

  const auto input = make_document(Json::object({}));
  const auto decoded =
      oascpp::decode<EigenSchemaModel>(input.root(), compiled_schema.value(), compiled_schema.value().root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_FLOAT_EQ(decoded.value().position(0), 1.0F);
  EXPECT_FLOAT_EQ(decoded.value().position(1), 2.0F);
  EXPECT_FLOAT_EQ(decoded.value().position(2), 3.0F);
  EXPECT_EQ(decoded.value().transform(0, 0), 1);
  EXPECT_EQ(decoded.value().transform(0, 1), 2);
  EXPECT_EQ(decoded.value().transform(1, 0), 3);
  EXPECT_EQ(decoded.value().transform(1, 1), 4);
  EXPECT_FLOAT_EQ(decoded.value().gains(0, 0), 0.5F);
  EXPECT_FLOAT_EQ(decoded.value().gains(1, 1), 2.0F);
  EXPECT_FALSE(decoded.value().offset.has_value());

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<EigenSchemaModel>(oascpp::field("position", &EigenSchemaModel::position),
                                          oascpp::field("transform", &EigenSchemaModel::transform),
                                          oascpp::field("gains", &EigenSchemaModel::gains),
                                          oascpp::field("offset", &EigenSchemaModel::offset))
                  .has_value());
  const auto runtime =
      bindings.decode<EigenSchemaModel>(input.root(), compiled_schema.value(), compiled_schema.value().root());
  ASSERT_TRUE(runtime.has_value());
  EXPECT_FLOAT_EQ(runtime.value().position(2), 3.0F);
  EXPECT_EQ(runtime.value().transform(1, 1), 4);
  EXPECT_FALSE(runtime.value().offset.has_value());
}

TEST(BindingEigen, invalid_shapes_and_elements_report_paths) {
  const auto document = make_document(Json::object({
      {"position", Json::array({1.0, "bad", 3.0})},
      {"weights", Json::array({0.25})},
      {"row_major", Json::array({Json::array({1, 2, 3}), Json::array({4, 5})})},
      {"col_major", Json::array({Json::array({7, 8, 9}), Json::array({10, "bad", 12})})},
      {"gains", "not-an-array"},
      {"scalar", Json::array({9})},
  }));

  const auto compiled = oascpp::decode<EigenModel>(document.root());
  ASSERT_FALSE(compiled.has_value());
  const auto& errors = compiled.diagnostics().errors();
  ASSERT_EQ(errors.size(), 5u);
  EXPECT_EQ(errors[0].instance_path.to_string(), "/position/1");
  EXPECT_EQ(errors[0].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/weights");
  EXPECT_EQ(errors[1].code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[2].instance_path.to_string(), "/row_major/1");
  EXPECT_EQ(errors[2].code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[3].instance_path.to_string(), "/col_major/1/1");
  EXPECT_EQ(errors[3].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[4].instance_path.to_string(), "/gains");
  EXPECT_EQ(errors[4].code, oascpp::schema::SchemaError::type_mismatch);

  const oascpp::Bindings bindings = make_model_bindings();
  const auto runtime = bindings.decode<EigenModel>(document.root());
  ASSERT_FALSE(runtime.has_value());
  const auto& runtime_errors = runtime.diagnostics().errors();
  ASSERT_EQ(runtime_errors.size(), errors.size());
  for (std::size_t index = 0; index < errors.size(); ++index) {
    EXPECT_EQ(runtime_errors[index].instance_path.to_string(), errors[index].instance_path.to_string());
    EXPECT_EQ(runtime_errors[index].code, errors[index].code);
  }
}

TEST(BindingEigen, successful_decode_does_not_allocate_beyond_context_baseline) {
  if (!oascpp_test::allocation_tracking_available) {
    GTEST_SKIP() << "global allocation tracking is unavailable under AddressSanitizer";
  }
  const auto document = make_valid_model_document();
  const oascpp::Bindings bindings = make_model_bindings();
  const std::size_t baseline = decode_context_allocation_baseline();

  std::size_t runtime_allocations = 0;
  std::optional<oascpp::DecodeResult<EigenModel>> runtime;
  {
    oascpp_test::AllocationTrackingScope scope;
    runtime.emplace(bindings.decode<EigenModel>(document.root()));
    runtime_allocations = scope.allocations();
  }
  EXPECT_EQ(runtime_allocations, baseline);
  ASSERT_TRUE(runtime.has_value());
  ASSERT_TRUE(runtime->has_value());

  std::size_t static_allocations = 0;
  std::optional<oascpp::DecodeResult<EigenModel>> compiled;
  {
    oascpp_test::AllocationTrackingScope scope;
    compiled.emplace(oascpp::decode<EigenModel>(document.root()));
    static_allocations = scope.allocations();
  }
  EXPECT_EQ(static_allocations, baseline);
  ASSERT_TRUE(compiled.has_value());
  ASSERT_TRUE(compiled->has_value());
}

}  // namespace
