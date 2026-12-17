#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <oascpp/binding.hpp>
#include <oascpp/detail/small_vector.hpp>
#include <oascpp/schema/compiler.hpp>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "allocation_counter.hpp"
#include "json_dsl.hpp"

// Binding headers must stay free of optional third-party integrations: the
// extension headers are opt-in and only included explicitly.
#if defined(OASCPP_HAS_EIGEN) || defined(OASCPP_HAS_GLM) || defined(OASCPP_HAS_COLORCPP)
#error "binding headers must not include extension headers automatically"
#endif

using oascpp_test::Json;
using oascpp_test::make_document;

namespace binding_codec_test {

struct FixedVec {
  std::array<float, 3> values{};
};

struct FixedMat {
  std::array<int, 4> values{};
};

struct ComputedValue {
  int doubled = 0;
};

struct RuntimeVec {
  std::array<int, 2> values{};
};

struct RuntimeMatRow {
  std::array<int, 6> values{};
};

struct RuntimeMatCol {
  std::array<int, 6> values{};
};

struct RuntimeComputed {
  int tripled = 0;
};

struct NestedHolder {
  FixedVec vec;
  FixedMat mat;
  ComputedValue computed;
  std::optional<FixedVec> optional_vec;
};

struct RuntimeHolder {
  RuntimeVec vec;
  RuntimeMatRow row;
  RuntimeMatCol col;
  RuntimeComputed computed;
};

struct Rebindable {
  int value = 0;
};

struct HeapBacked {
  std::string text;
};

struct LargeInline {
  std::array<unsigned char, oascpp::max_inline_binding_size + 1> bytes{};
};

struct MaxInline {
  std::array<unsigned char, oascpp::max_inline_binding_size> bytes{};
};

struct NonTrivialDestructor {
  int value = 0;
  ~NonTrivialDestructor() {}
};

struct NameProbe {
  int first = 0;
  int second = 0;
};

struct SchemaAwareChild {
  int value = 0;
};

struct SchemaAwareOutput {
  int scaled = 0;
};

struct SchemaAwareHolder {
  SchemaAwareOutput custom;
};

struct VerifyElement {
  int value = 0;
};

struct VerifyArray {
  std::array<VerifyElement, 2> items{};
};

struct RuntimeComputedCodec {
  int multiplier = 1;

  template <class Decoder>
  bool decode(Decoder& decoder, oascpp::ValueView input, RuntimeComputed& output) const {
    int value = 0;
    if (!decoder.template decode<int>(input, value)) {
      return false;
    }
    output.tripled = value * multiplier;
    return true;
  }
};

}  // namespace binding_codec_test

namespace oascpp {

template <>
struct BindingValueCodec<binding_codec_test::FixedVec> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, binding_codec_test::FixedVec& output) {
    return decode_fixed_array<float, 3>(decoder, input, output,
                                        [](const auto& values, auto& target) { target.values = values; });
  }
};

template <>
struct BindingValueCodec<binding_codec_test::FixedMat> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, binding_codec_test::FixedMat& output) {
    return decode_fixed_matrix<int, 2, 2>(decoder, FixedMatrixEncoding::nested_rows, input, output,
                                          [](const auto& values, auto& target) { target.values = values; });
  }
};

template <>
struct BindingValueCodec<binding_codec_test::ComputedValue> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, binding_codec_test::ComputedValue& output) {
    int value = 0;
    if (!decoder.template decode<int>(input, value)) {
      return false;
    }
    output.doubled = value * 2;
    return true;
  }
};

template <>
struct BindingValueCodec<binding_codec_test::SchemaAwareOutput> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = true;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, binding_codec_test::SchemaAwareOutput& output) {
    binding_codec_test::SchemaAwareChild child{};
    if (!decoder.template decode<binding_codec_test::SchemaAwareChild>(input, child)) {
      return false;
    }
    output.scaled = child.value * 3;
    return true;
  }
};

}  // namespace oascpp

OASCPP_STATIC_BIND(binding_codec_test::NestedHolder,
                   oascpp::static_field("vec", &binding_codec_test::NestedHolder::vec),
                   oascpp::static_field("mat", &binding_codec_test::NestedHolder::mat),
                   oascpp::static_field("computed", &binding_codec_test::NestedHolder::computed),
                   oascpp::static_field("optional_vec", &binding_codec_test::NestedHolder::optional_vec));

OASCPP_STATIC_BIND(binding_codec_test::SchemaAwareChild,
                   oascpp::static_field("value", &binding_codec_test::SchemaAwareChild::value));

OASCPP_STATIC_BIND(binding_codec_test::SchemaAwareHolder,
                   oascpp::static_field("custom", &binding_codec_test::SchemaAwareHolder::custom));

namespace {

using namespace binding_codec_test;

// DecodeContext construction itself can allocate under debug standard libraries
// (for example MSVC iterator-debugging container proxies). Measuring that cost
// separately keeps the assertion below equivalent to "a successful decode adds
// no allocations of its own".
std::size_t decode_context_allocation_baseline() {
  oascpp_test::AllocationTrackingScope scope;
  oascpp::detail::DecodeContext context;
  static_cast<void>(context);
  return scope.allocations();
}

static_assert(oascpp::detail::is_inline_binding_value<FixedVec>);
static_assert(oascpp::detail::is_inline_binding_value<RuntimeMatRow>);
static_assert(oascpp::detail::is_inline_binding_value<MaxInline>);
static_assert(!oascpp::detail::is_inline_binding_value<std::vector<float>>);
static_assert(!oascpp::detail::is_inline_binding_value<HeapBacked>);
static_assert(!oascpp::detail::is_inline_binding_value<LargeInline>);
static_assert(!oascpp::detail::is_inline_binding_value<NonTrivialDestructor>);
static_assert(oascpp::detail::has_binding_value_codec<FixedVec>);
static_assert(!oascpp::detail::needs_child_schema<FixedVec>);
static_assert(!oascpp::detail::needs_child_schema<std::vector<FixedVec>>);
static_assert(oascpp::detail::needs_child_schema<SchemaAwareOutput>);

constexpr auto duplicate_field_table =
    std::make_tuple(oascpp::field("value", &NameProbe::first), oascpp::field("value", &NameProbe::second));
constexpr auto unique_field_table =
    std::make_tuple(oascpp::field("first", &NameProbe::first), oascpp::field("second", &NameProbe::second));
constexpr auto empty_field_table = std::make_tuple(oascpp::field("", &NameProbe::first));
static_assert(oascpp::detail::static_fields_have_duplicate_name(duplicate_field_table));
static_assert(!oascpp::detail::static_fields_have_duplicate_name(unique_field_table));
static_assert(oascpp::detail::static_fields_have_empty_name(empty_field_table));

TEST(BindingCodec, compile_time_codecs_work_in_static_and_runtime_paths) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<NestedHolder>(oascpp::field("vec", &NestedHolder::vec),
                                      oascpp::field("mat", &NestedHolder::mat),
                                      oascpp::field("computed", &NestedHolder::computed),
                                      oascpp::field("optional_vec", &NestedHolder::optional_vec))
                  .has_value());
  EXPECT_TRUE(bindings.verify<NestedHolder>().has_value());

  const auto document = make_document(Json::object({
      {"vec", Json::array({1.5, 2.5, 3.5})},
      {"mat", Json::array({Json::array({1, 2}), Json::array({3, 4})})},
      {"computed", 7},
      {"optional_vec", nullptr},
  }));

  const auto runtime = bindings.decode<NestedHolder>(document.root());
  ASSERT_TRUE(runtime.has_value());
  EXPECT_EQ(runtime.value().vec.values, (std::array<float, 3>{1.5F, 2.5F, 3.5F}));
  EXPECT_EQ(runtime.value().mat.values, (std::array<int, 4>{1, 2, 3, 4}));
  EXPECT_EQ(runtime.value().computed.doubled, 14);
  EXPECT_FALSE(runtime.value().optional_vec.has_value());

  const auto compiled = oascpp::decode<NestedHolder>(document.root());
  ASSERT_TRUE(compiled.has_value());
  EXPECT_EQ(compiled.value().vec.values, runtime.value().vec.values);
  EXPECT_EQ(compiled.value().mat.values, runtime.value().mat.values);
  EXPECT_EQ(compiled.value().computed.doubled, 14);
}

TEST(BindingCodec, runtime_registrations_decode_arrays_matrices_and_inline_codecs) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<RuntimeHolder>(
                      oascpp::field("vec", &RuntimeHolder::vec), oascpp::field("row", &RuntimeHolder::row),
                      oascpp::field("col", &RuntimeHolder::col), oascpp::field("computed", &RuntimeHolder::computed))
                  .has_value());

  const auto missing = bindings.verify<RuntimeHolder>();
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().code, oascpp::BindingError::not_registered);

  ASSERT_TRUE(
      (bindings
           .bind_fixed_array<RuntimeVec, int, 2>([](const auto& values, RuntimeVec& output) { output.values = values; })
           .has_value()));
  ASSERT_TRUE((bindings
                   .bind_fixed_matrix<RuntimeMatRow, int, 2, 3>(
                       oascpp::FixedMatrixEncoding::flat_row_major,
                       [](const auto& values, RuntimeMatRow& output) { output.values = values; })
                   .has_value()));
  ASSERT_TRUE((bindings
                   .bind_fixed_matrix<RuntimeMatCol, int, 2, 3>(
                       oascpp::FixedMatrixEncoding::flat_column_major,
                       [](const auto& values, RuntimeMatCol& output) { output.values = values; })
                   .has_value()));
  ASSERT_TRUE(bindings.bind_inline_codec<RuntimeComputed>(RuntimeComputedCodec{3}).has_value());
  EXPECT_TRUE(bindings.verify<RuntimeHolder>().has_value());

  const auto document = make_document(Json::object({
      {"vec", Json::array({7, 9})},
      {"row", Json::array({1, 2, 3, 4, 5, 6})},
      {"col", Json::array({1, 2, 3, 4, 5, 6})},
      {"computed", 5},
  }));
  const auto decoded = bindings.decode<RuntimeHolder>(document.root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded.value().vec.values, (std::array<int, 2>{7, 9}));
  EXPECT_EQ(decoded.value().row.values, (std::array<int, 6>{1, 2, 3, 4, 5, 6}));
  EXPECT_EQ(decoded.value().col.values, (std::array<int, 6>{1, 3, 5, 2, 4, 6}));
  EXPECT_EQ(decoded.value().computed.tripled, 15);
}

TEST(BindingCodec, fixed_layout_errors_report_accurate_paths) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<RuntimeHolder>(
                      oascpp::field("vec", &RuntimeHolder::vec), oascpp::field("row", &RuntimeHolder::row),
                      oascpp::field("col", &RuntimeHolder::col), oascpp::field("computed", &RuntimeHolder::computed))
                  .has_value());
  ASSERT_TRUE(
      (bindings
           .bind_fixed_array<RuntimeVec, int, 2>([](const auto& values, RuntimeVec& output) { output.values = values; })
           .has_value()));
  ASSERT_TRUE((bindings
                   .bind_fixed_matrix<RuntimeMatRow, int, 2, 3>(
                       oascpp::FixedMatrixEncoding::flat_row_major,
                       [](const auto& values, RuntimeMatRow& output) { output.values = values; })
                   .has_value()));
  ASSERT_TRUE((bindings
                   .bind_fixed_matrix<RuntimeMatCol, int, 2, 3>(
                       oascpp::FixedMatrixEncoding::flat_column_major,
                       [](const auto& values, RuntimeMatCol& output) { output.values = values; })
                   .has_value()));
  ASSERT_TRUE(bindings.bind_inline_codec<RuntimeComputed>(RuntimeComputedCodec{}).has_value());

  const auto document = make_document(Json::object({
      {"vec", Json::array({1})},
      {"row", Json::array({1, 2, "bad", 4, 5, 6})},
      {"col", Json::array({1, 2, 3, 4, 5})},
      {"computed", "not-an-int"},
  }));
  const auto failed = bindings.decode<RuntimeHolder>(document.root());
  ASSERT_FALSE(failed.has_value());
  const auto& errors = failed.diagnostics().errors();
  ASSERT_EQ(errors.size(), 4u);
  EXPECT_EQ(errors[0].instance_path.to_string(), "/vec");
  EXPECT_EQ(errors[0].code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/row/2");
  EXPECT_EQ(errors[1].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[2].instance_path.to_string(), "/col");
  EXPECT_EQ(errors[2].code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[3].instance_path.to_string(), "/computed");
  EXPECT_EQ(errors[3].code, oascpp::schema::SchemaError::type_mismatch);

  const auto matrix_document = make_document(Json::object({
      {"vec", Json::array({1.0, 2.0, 3.0})},
      {"mat", Json::array({Json::array({1, 2}), Json::array({3})})},
      {"computed", 1},
  }));
  const auto matrix_failed = oascpp::decode<NestedHolder>(matrix_document.root());
  ASSERT_FALSE(matrix_failed.has_value());
  ASSERT_EQ(matrix_failed.diagnostics().errors().size(), 1u);
  EXPECT_EQ(matrix_failed.diagnostics().errors()[0].instance_path.to_string(), "/mat/1");
  EXPECT_EQ(matrix_failed.diagnostics().errors()[0].code, oascpp::CoreError::invalid_value);
}

TEST(BindingCodec, schema_defaults_fill_missing_codec_fields) {
  const auto schema_document = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"vec", Json::object({{"type", "array"}, {"default", Json::array({1.0, 2.0, 3.0})}})},
                         {"mat", Json::object({{"type", "array"},
                                               {"default", Json::array({Json::array({1, 2}), Json::array({3, 4})})}})},
                         {"computed", Json::object({{"type", "integer"}, {"default", 6}})},
                         {"optional_vec", Json::object({{"type", "array"}})},
                     })},
  }));
  const auto compiled = oascpp::schema::compile_schema(schema_document);
  ASSERT_TRUE(compiled.has_value());

  const auto input_document = make_document(Json::object({}));
  const auto decoded = oascpp::decode<NestedHolder>(input_document.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded.value().vec.values, (std::array<float, 3>{1.0F, 2.0F, 3.0F}));
  EXPECT_EQ(decoded.value().mat.values, (std::array<int, 4>{1, 2, 3, 4}));
  EXPECT_EQ(decoded.value().computed.doubled, 12);
}

TEST(BindingCodec, schema_aware_codec_receives_child_schema) {
  const auto schema_document = make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"custom",
            Json::object({
                {"type", "object"},
                {"properties", Json::object({{"value", Json::object({{"type", "integer"}, {"default", 7}})}})},
            })},
       })},
  }));
  const auto compiled_schema = oascpp::schema::compile_schema(schema_document);
  ASSERT_TRUE(compiled_schema.has_value());

  const auto input = make_document(Json::object({{"custom", Json::object({})}}));
  const auto decoded =
      oascpp::decode<SchemaAwareHolder>(input.root(), compiled_schema.value(), compiled_schema.value().root());
  ASSERT_TRUE(decoded.has_value()) << decoded.diagnostics().summary();
  EXPECT_EQ(decoded.value().custom.scaled, 21);
}

TEST(BindingCodec, schema_aware_codec_receives_child_schema_through_runtime_bindings) {
  const auto schema_document = make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"custom",
            Json::object({
                {"type", "object"},
                {"properties", Json::object({{"value", Json::object({{"type", "integer"}, {"default", 7}})}})},
            })},
       })},
  }));
  const auto compiled_schema = oascpp::schema::compile_schema(schema_document);
  ASSERT_TRUE(compiled_schema.has_value());

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<SchemaAwareHolder>(oascpp::field("custom", &SchemaAwareHolder::custom)).has_value());
  ASSERT_TRUE(bindings.bind<SchemaAwareChild>(oascpp::field("value", &SchemaAwareChild::value)).has_value());

  const auto input = make_document(Json::object({{"custom", Json::object({})}}));
  const auto decoded =
      bindings.decode<SchemaAwareHolder>(input.root(), compiled_schema.value(), compiled_schema.value().root());
  ASSERT_TRUE(decoded.has_value()) << decoded.diagnostics().summary();
  EXPECT_EQ(decoded.value().custom.scaled, 21);
}

TEST(BindingCodec, struct_binding_rejects_empty_and_duplicate_field_names) {
  oascpp::Bindings bindings;
  const auto empty_name = bindings.bind<Rebindable>(oascpp::field("", &Rebindable::value));
  ASSERT_FALSE(empty_name.has_value());
  EXPECT_EQ(empty_name.error().code, oascpp::CoreError::invalid_value);

  const auto duplicate_name =
      bindings.bind<Rebindable>(oascpp::field("value", &Rebindable::value), oascpp::field("value", &Rebindable::value));
  ASSERT_FALSE(duplicate_name.has_value());
  EXPECT_EQ(duplicate_name.error().code, oascpp::CoreError::invalid_value);

  const auto valid = bindings.bind<Rebindable>(oascpp::field("value", &Rebindable::value));
  EXPECT_TRUE(valid.has_value());
}

TEST(BindingCodec, duplicate_inline_registrations_are_rejected) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind_inline_codec<RuntimeComputed>(RuntimeComputedCodec{2}).has_value());
  const auto duplicate_codec = bindings.bind_inline_codec<RuntimeComputed>(RuntimeComputedCodec{3});
  ASSERT_FALSE(duplicate_codec.has_value());
  EXPECT_EQ(duplicate_codec.error().code, oascpp::CoreError::invalid_value);

  ASSERT_TRUE(
      (bindings
           .bind_fixed_array<RuntimeVec, int, 2>([](const auto& values, RuntimeVec& output) { output.values = values; })
           .has_value()));
  const auto duplicate_array = bindings.bind_fixed_array<RuntimeVec, int, 2>(
      [](const auto& values, RuntimeVec& output) { output.values = values; });
  ASSERT_FALSE(duplicate_array.has_value());
  EXPECT_EQ(duplicate_array.error().code, oascpp::CoreError::invalid_value);
}

TEST(BindingCodec, verify_checks_fixed_layout_element_bindings) {
  oascpp::Bindings bindings;
  ASSERT_TRUE((bindings
                   .bind_fixed_array<VerifyArray, VerifyElement, 2>(
                       [](const auto& values, VerifyArray& output) { output.items = values; })
                   .has_value()));

  const auto missing = bindings.verify<VerifyArray>();
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().code, oascpp::BindingError::not_registered);

  ASSERT_TRUE(bindings.bind<VerifyElement>(oascpp::field("value", &VerifyElement::value)).has_value());
  EXPECT_TRUE(bindings.verify<VerifyArray>().has_value());
}

TEST(BindingCodec, successful_codec_decodes_do_not_allocate) {
  if (!oascpp_test::allocation_tracking_available) {
    GTEST_SKIP() << "global allocation tracking is unavailable under AddressSanitizer";
  }
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<RuntimeHolder>(
                      oascpp::field("vec", &RuntimeHolder::vec), oascpp::field("row", &RuntimeHolder::row),
                      oascpp::field("col", &RuntimeHolder::col), oascpp::field("computed", &RuntimeHolder::computed))
                  .has_value());
  ASSERT_TRUE(
      (bindings
           .bind_fixed_array<RuntimeVec, int, 2>([](const auto& values, RuntimeVec& output) { output.values = values; })
           .has_value()));
  ASSERT_TRUE((bindings
                   .bind_fixed_matrix<RuntimeMatRow, int, 2, 3>(
                       oascpp::FixedMatrixEncoding::flat_row_major,
                       [](const auto& values, RuntimeMatRow& output) { output.values = values; })
                   .has_value()));
  ASSERT_TRUE((bindings
                   .bind_fixed_matrix<RuntimeMatCol, int, 2, 3>(
                       oascpp::FixedMatrixEncoding::flat_column_major,
                       [](const auto& values, RuntimeMatCol& output) { output.values = values; })
                   .has_value()));
  ASSERT_TRUE(bindings.bind_inline_codec<RuntimeComputed>(RuntimeComputedCodec{4}).has_value());

  const auto runtime_document = make_document(Json::object({
      {"vec", Json::array({1, 2})},
      {"row", Json::array({1, 2, 3, 4, 5, 6})},
      {"col", Json::array({1, 2, 3, 4, 5, 6})},
      {"computed", 3},
  }));
  const auto static_document = make_document(Json::object({
      {"vec", Json::array({1.0, 2.0, 3.0})},
      {"mat", Json::array({Json::array({1, 2}), Json::array({3, 4})})},
      {"computed", 5},
  }));
  const std::size_t context_baseline = decode_context_allocation_baseline();

  std::size_t runtime_allocations = 0;
  std::optional<oascpp::DecodeResult<RuntimeHolder>> runtime;
  {
    oascpp_test::AllocationTrackingScope scope;
    runtime.emplace(bindings.decode<RuntimeHolder>(runtime_document.root()));
    runtime_allocations = scope.allocations();
  }
  EXPECT_EQ(runtime_allocations, context_baseline);
  ASSERT_TRUE(runtime.has_value());
  ASSERT_TRUE(runtime->has_value()) << runtime->diagnostics().summary();

  std::size_t static_allocations = 0;
  std::optional<oascpp::DecodeResult<NestedHolder>> decoded;
  {
    oascpp_test::AllocationTrackingScope scope;
    decoded.emplace(oascpp::decode<NestedHolder>(static_document.root()));
    static_allocations = scope.allocations();
  }
  EXPECT_EQ(static_allocations, context_baseline);
  ASSERT_TRUE(decoded.has_value());
  ASSERT_TRUE(decoded->has_value()) << decoded->diagnostics().summary();
}

TEST(BindingCodec, small_vector_copy_and_move_preserve_inline_and_heap_storage) {
  oascpp::detail::SmallVector<int, 2> inline_source;
  inline_source.push_back(1);
  inline_source.push_back(2);
  oascpp::detail::SmallVector<int, 2> inline_copy(inline_source);
  ASSERT_EQ(inline_copy.size(), 2u);
  EXPECT_EQ(inline_copy[0], 1);
  EXPECT_EQ(inline_copy[1], 2);

  oascpp::detail::SmallVector<int, 2> heap_source;
  for (int value = 0; value < 5; ++value) {
    heap_source.push_back(value);
  }
  oascpp::detail::SmallVector<int, 2> heap_copy(heap_source);
  ASSERT_EQ(heap_copy.size(), 5u);
  for (std::size_t index = 0; index < heap_copy.size(); ++index) {
    EXPECT_EQ(heap_copy[index], static_cast<int>(index));
  }

  // Copy assignment must work in both directions: heap -> inline and inline -> heap.
  oascpp::detail::SmallVector<int, 2> target;
  target = heap_copy;
  ASSERT_EQ(target.size(), 5u);
  EXPECT_EQ(target[4], 4);
  target = inline_source;
  ASSERT_EQ(target.size(), 2u);
  EXPECT_EQ(target[1], 2);
  auto& self_alias = target;
  target = self_alias;
  ASSERT_EQ(target.size(), 2u);

  oascpp::detail::SmallVector<int, 2> moved(std::move(heap_copy));
  ASSERT_EQ(moved.size(), 5u);
  EXPECT_EQ(moved[3], 3);
  EXPECT_TRUE(heap_copy.empty());

  oascpp::detail::SmallVector<int, 2> move_target;
  move_target.push_back(9);
  move_target.push_back(9);
  move_target.push_back(9);
  move_target = std::move(moved);
  ASSERT_EQ(move_target.size(), 5u);
  EXPECT_EQ(move_target[0], 0);
  EXPECT_TRUE(moved.empty());

  move_target.pop_back();
  EXPECT_EQ(move_target.size(), 4u);
  EXPECT_EQ(move_target.back(), 3);
}

}  // namespace
