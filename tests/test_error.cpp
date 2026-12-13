#include <gtest/gtest.h>

#include <cstddef>
#include <oascpp/binding.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/error.hpp>
#include <oascpp/schema/schema.hpp>
#include <string>
#include <string_view>
#include <utility>

#include "json_dsl.hpp"

TEST(Oascpp, error_path_formats_a_json_pointer) {
  oascpp::ErrorPath path;
  path.push_key("paths").push_key("/pets").push_index(0).push_key("get").push_key("");

  EXPECT_TRUE(!path.empty());
  EXPECT_EQ(path.depth(), std::size_t{5});
  EXPECT_EQ(path.tokens().size(), std::size_t{5});
  EXPECT_EQ(path.to_string(), std::string("/paths/~1pets/0/get/"));
}

TEST(Oascpp, error_path_empty_formats_as_the_root_pointer) {
  const oascpp::ErrorPath path;
  EXPECT_TRUE(path.empty());
  EXPECT_EQ(path.depth(), std::size_t{0});
  EXPECT_EQ(path.to_string(), std::string());
}

TEST(Oascpp, validation_result_accumulates_errors) {
  oascpp::ValidationResult result;
  EXPECT_TRUE(result.ok());
  EXPECT_TRUE(result.complete());
  EXPECT_TRUE(result.empty());
  EXPECT_EQ(result.error_count(), std::size_t{0});
  EXPECT_TRUE(result.first_error() == nullptr);
  EXPECT_FALSE(static_cast<bool>(result.first_error_code()));

  oascpp::ValidationError error;
  error.code = oascpp::schema::SchemaError::object_required;
  error.instance_path.push_key("name");
  error.message = "missing required member";
  error.expected = "string";
  oascpp::detail::ValidationResultAccess::add_error(result, std::move(error));
  oascpp::detail::ValidationResultAccess::add(result, oascpp::schema::SchemaError::type_mismatch);

  EXPECT_TRUE(!result.ok());
  EXPECT_EQ(result.error_count(), std::size_t{2});
  EXPECT_TRUE(result.first_error() != nullptr);
  EXPECT_TRUE(result.first_error_code() == oascpp::schema::SchemaError::object_required);
  EXPECT_EQ(result.first_error()->instance_path.to_string(), std::string("/name"));
  EXPECT_TRUE(result.errors().back().code == oascpp::schema::SchemaError::type_mismatch);

  oascpp::detail::ValidationResultAccess::clear(result);
  EXPECT_TRUE(result.ok());
  EXPECT_TRUE(result.complete());
  EXPECT_TRUE(result.first_error() == nullptr);
}

TEST(Oascpp, error_codes_have_stable_names) {
  EXPECT_EQ(oascpp::to_string(oascpp::CoreError::none), std::string_view("none"));
  EXPECT_EQ(oascpp::schema::to_string(oascpp::schema::SchemaError::type_mismatch), std::string_view("type_mismatch"));
  EXPECT_EQ(oascpp::to_string(oascpp::CoreError::max_depth_exceeded), std::string_view("max_depth_exceeded"));
  EXPECT_EQ(oascpp::openapi::to_string(oascpp::openapi::OpenApiError::route_not_found),
            std::string_view("route_not_found"));
  EXPECT_EQ(oascpp::to_string(oascpp::BindingError::not_registered), std::string_view("binding_not_registered"));
  EXPECT_TRUE(oascpp::to_string(static_cast<oascpp::CoreError>(60000)) == std::string_view("unknown"));
}

namespace {

enum class CustomDomainError {
  bad_uuid = 1,
};

class CustomDomainCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "custom.domain"; }
  std::string message(int ev) const override { return ev == 1 ? "bad_uuid" : "unknown"; }
};

const std::error_category& custom_domain_category() noexcept {
  static const CustomDomainCategory instance;
  return instance;
}

std::error_code make_custom_error(CustomDomainError e) noexcept {
  return std::error_code(static_cast<int>(e), custom_domain_category());
}

struct CustomUuid {
  std::string raw;
};

}  // namespace

TEST(Oascpp, error_categories_and_custom_user_error_code_passthrough) {
  static_assert(std::is_error_code_enum<oascpp::CoreError>::value);
  static_assert(std::is_error_code_enum<oascpp::schema::SchemaError>::value);
  static_assert(std::is_error_code_enum<oascpp::openapi::OpenApiError>::value);
  static_assert(std::is_error_code_enum<oascpp::BindingError>::value);
  static_assert(std::is_error_condition_enum<oascpp::ErrorCondition>::value);

  const std::error_code none_ec = oascpp::CoreError::none;
  EXPECT_FALSE(static_cast<bool>(none_ec));
  EXPECT_EQ(&none_ec.category(), &oascpp::core_error_category());
  EXPECT_STREQ(none_ec.category().name(), "oascpp.core");

  const std::error_code req_ec = oascpp::schema::SchemaError::object_required;
  EXPECT_TRUE(static_cast<bool>(req_ec));
  EXPECT_EQ(&req_ec.category(), &oascpp::schema::schema_error_category());
  EXPECT_STREQ(req_ec.category().name(), "oascpp.schema");
  EXPECT_EQ(req_ec.message(), std::string("object_required"));
  EXPECT_EQ(req_ec, oascpp::ErrorCondition::validation_error);
  EXPECT_NE(req_ec, oascpp::ErrorCondition::schema_error);

  EXPECT_EQ(std::error_code(oascpp::CoreError::parse_error), oascpp::ErrorCondition::parse_error);
  EXPECT_EQ(std::error_code(oascpp::CoreError::max_depth_exceeded), oascpp::ErrorCondition::schema_error);
  EXPECT_EQ(std::error_code(oascpp::schema::SchemaError::schema_invalid), oascpp::ErrorCondition::schema_error);

  const std::error_code route_ec = oascpp::openapi::OpenApiError::route_not_found;
  EXPECT_EQ(&route_ec.category(), &oascpp::openapi::openapi_error_category());
  EXPECT_STREQ(route_ec.category().name(), "oascpp.openapi");
  EXPECT_EQ(route_ec, oascpp::ErrorCondition::openapi_error);

  const std::error_code bind_ec = oascpp::BindingError::not_registered;
  EXPECT_EQ(&bind_ec.category(), &oascpp::binding_error_category());
  EXPECT_STREQ(bind_ec.category().name(), "oascpp.binding");
  EXPECT_EQ(bind_ec, oascpp::ErrorCondition::binding_error);

  const std::error_condition cond = oascpp::ErrorCondition::openapi_error;
  EXPECT_EQ(&cond.category(), &oascpp::error_condition_category());
  EXPECT_STREQ(cond.category().name(), "oascpp.condition");
  EXPECT_EQ(cond.message(), std::string("openapi_error"));

  // User-defined std::error_category passes verbatim through bind_custom -> DecodeResult -> ValidationError::code.
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind_custom<CustomUuid>([](oascpp::ValueView v) -> oascpp::Result<CustomUuid> {
                    if (!v.is_string() || v.as_string().size() != 36) {
                      return oascpp::Error{make_custom_error(CustomDomainError::bad_uuid), "invalid uuid"};
                    }
                    return CustomUuid{std::string(v.as_string())};
                  })
                  .has_value());
  const auto doc = oascpp_test::make_document(oascpp_test::Json("not-a-uuid"));
  const auto decoded = bindings.decode<CustomUuid>(doc.root());
  ASSERT_FALSE(decoded.has_value());
  EXPECT_EQ(decoded.error().first_error_code(), make_custom_error(CustomDomainError::bad_uuid));
  EXPECT_STREQ(decoded.error().first_error_code().category().name(), "custom.domain");
}

TEST(Oascpp, max_depth_exceeded_reported_for_compile_and_validation) {
  using oascpp_test::Json;
  using oascpp_test::make_document;

  // Compile depth exceeded: nested items 4 levels deep with max_depth = 2.
  {
    const auto schema_doc = make_document(Json::object({
        {"type", "array"},
        {"items", Json::object({{"type", "array"}, {"items", Json::object({{"type", "integer"}})}})},
    }));
    oascpp::schema::CompileOptions opts;
    opts.max_depth = 2;
    const auto compiled = oascpp::schema::Schema::compile(schema_doc, opts);
    ASSERT_FALSE(compiled.has_value());
    EXPECT_EQ(compiled.error().code, oascpp::CoreError::max_depth_exceeded);
  }

  // Validation depth exceeded: recursive array schema with max_depth = 2.
  {
    const auto schema_doc = make_document(Json::object({
        {"type", "array"},
        {"items", Json::object({{"$ref", "#"}})},
    }));
    const auto compiled = oascpp::schema::Schema::compile(schema_doc);
    ASSERT_TRUE(compiled.has_value());
    const auto instance_doc = make_document(Json::array({Json::array({Json::array({})})}));
    oascpp::schema::ValidationOptions vopts;
    vopts.max_depth = 2;
    const oascpp::ValidationResult res = compiled->validate(instance_doc.root(), vopts);
    EXPECT_EQ(res.status(), oascpp::ValidationStatus::invalid);
    EXPECT_EQ(res.first_error_code(), oascpp::CoreError::max_depth_exceeded);
  }
}

TEST(Oascpp, validation_status_distinguishes_valid_incomplete_and_invalid) {
  EXPECT_EQ(oascpp::to_string(oascpp::ValidationStatus::valid), std::string_view("valid"));
  EXPECT_EQ(oascpp::to_string(oascpp::ValidationStatus::invalid), std::string_view("invalid"));
  EXPECT_EQ(oascpp::to_string(oascpp::ValidationStatus::incomplete), std::string_view("incomplete"));
  EXPECT_EQ(oascpp::to_string(static_cast<oascpp::ValidationStatus>(99)), std::string_view("unknown"));

  oascpp::ValidationResult result;
  EXPECT_EQ(result.status(), oascpp::ValidationStatus::valid);
  EXPECT_TRUE(result.ok());
  EXPECT_EQ(result.summary(), std::string("valid"));

  oascpp::detail::ValidationResultAccess::mark_incomplete(result);
  EXPECT_EQ(result.status(), oascpp::ValidationStatus::incomplete);
  EXPECT_FALSE(result.ok());
  EXPECT_FALSE(result.complete());
  EXPECT_EQ(result.summary(), std::string("incomplete (missing pattern_matcher or format_checker)"));

  // Invalid takes precedence over incomplete.
  oascpp::detail::ValidationResultAccess::mark_invalid(result);
  EXPECT_EQ(result.status(), oascpp::ValidationStatus::invalid);
  EXPECT_FALSE(result.ok());
  EXPECT_EQ(result.summary(), std::string("invalid"));
}

TEST(Oascpp, validation_error_to_string_formats_all_variants) {
  {
    oascpp::ValidationError err;
    err.code = oascpp::schema::SchemaError::numeric_minimum;
    err.instance_path.push_key("age");
    err.keyword = "minimum";
    err.message = "value is below the minimum";
    err.expected = ">= 0";
    err.actual = "-5";
    EXPECT_EQ(err.to_string(), std::string("/age: [minimum] value is below the minimum (expected >= 0, got -5)"));
  }
  {
    // Empty instance_path renders as "/", empty keyword omitted, empty message falls back to code name.
    oascpp::ValidationError err;
    err.code = oascpp::schema::SchemaError::type_mismatch;
    EXPECT_EQ(err.to_string(), std::string("/: type_mismatch"));
  }
  {
    // Only expected populated.
    oascpp::ValidationError err;
    err.code = oascpp::schema::SchemaError::object_required;
    err.instance_path.push_key("name");
    err.message = "missing required member";
    err.expected = "present";
    EXPECT_EQ(err.to_string(), std::string("/name: missing required member (expected present)"));
  }
  {
    // Only actual populated.
    oascpp::ValidationError err;
    err.code = oascpp::CoreError::invalid_value;
    err.instance_path.push_key("status");
    err.keyword = "enum";
    err.message = "unexpected value";
    err.actual = "archived";
    EXPECT_EQ(err.to_string(), std::string("/status: [enum] unexpected value (got archived)"));
  }
}

TEST(Oascpp, validation_result_summary_truncates_with_max_errors) {
  oascpp::ValidationResult result;
  for (int i = 0; i < 4; ++i) {
    oascpp::ValidationError err;
    err.code = oascpp::schema::SchemaError::type_mismatch;
    err.instance_path.push_index(static_cast<std::size_t>(i));
    err.keyword = "type";
    err.message = "type does not match";
    oascpp::detail::ValidationResultAccess::add_error(result, std::move(err));
  }

  EXPECT_EQ(result.summary(0), std::string("invalid"));
  EXPECT_EQ(result.summary(2), std::string("/0: [type] type does not match\n"
                                           "/1: [type] type does not match\n"
                                           "... and 2 more error(s)"));
  EXPECT_EQ(result.summary(10), std::string("/0: [type] type does not match\n"
                                            "/1: [type] type does not match\n"
                                            "/2: [type] type does not match\n"
                                            "/3: [type] type does not match"));
}

TEST(Oascpp, validator_populates_keyword_expected_actual_and_incomplete_status) {
  using oascpp_test::Json;
  using oascpp_test::make_document;

  {
    auto compiled = oascpp::schema::Schema::compile(make_document(Json::object({
        {"type", "object"},
        {"required", Json::array({"name"})},
        {"properties", Json::object({
                           {"age", Json::object({{"type", "integer"}, {"minimum", 0}})},
                           {"score", Json::object({{"type", Json::array({"integer", "number"})}})},
                       })},
    })));
    ASSERT_TRUE(compiled.has_value());

    const auto doc = make_document(Json::object({
        {"age", -3},
        {"score", "high"},
    }));
    const oascpp::ValidationResult result = compiled.value().validate(doc.root());
    EXPECT_EQ(result.status(), oascpp::ValidationStatus::invalid);
    ASSERT_EQ(result.error_count(), std::size_t{3});

    bool saw_minimum = false;
    bool saw_required = false;
    bool saw_type = false;
    for (const oascpp::ValidationError& err : result.errors()) {
      if (err.code == oascpp::schema::SchemaError::numeric_minimum) {
        saw_minimum = true;
        EXPECT_EQ(err.keyword, std::string("minimum"));
        EXPECT_EQ(err.expected, std::string(">= 0"));
        EXPECT_EQ(err.actual, std::string("-3"));
        EXPECT_EQ(err.to_string(), std::string("/age: [minimum] value is below the minimum (expected >= 0, got -3)"));
      } else if (err.code == oascpp::schema::SchemaError::object_required) {
        saw_required = true;
        EXPECT_EQ(err.keyword, std::string("required"));
        EXPECT_EQ(err.expected, std::string("present"));
        EXPECT_EQ(err.actual, std::string("missing"));
        EXPECT_EQ(err.to_string(),
                  std::string("/name: [required] required property is missing (expected present, got missing)"));
      } else if (err.code == oascpp::schema::SchemaError::type_mismatch) {
        saw_type = true;
        EXPECT_EQ(err.keyword, std::string("type"));
        EXPECT_EQ(err.expected, std::string("number | integer"));
        EXPECT_EQ(err.actual, std::string("string"));
        EXPECT_EQ(err.to_string(),
                  std::string("/score: [type] type does not match (expected number | integer, got string)"));
      }
    }
    EXPECT_TRUE(saw_minimum);
    EXPECT_TRUE(saw_required);
    EXPECT_TRUE(saw_type);
  }

  {
    auto compiled = oascpp::schema::Schema::compile(make_document(Json::object({
        {"type", "string"},
        {"pattern", "^[a-z]+$"},
    })));
    ASSERT_TRUE(compiled.has_value());

    const auto doc = make_document(Json("abc"));
    const oascpp::ValidationResult result = compiled.value().validate(doc.root());
    EXPECT_EQ(result.status(), oascpp::ValidationStatus::incomplete);
    EXPECT_FALSE(result.ok());
    EXPECT_FALSE(result.complete());
    EXPECT_EQ(result.summary(), std::string("incomplete (missing pattern_matcher or format_checker)"));
  }
}

TEST(Oascpp, validator_populates_expected_and_actual_for_bounds_and_lengths) {
  using oascpp_test::Json;
  using oascpp_test::make_document;

  auto compiled = oascpp::schema::Schema::compile(make_document(Json::object({
      {"type", "object"},
      {"minProperties", 2},
      {"properties", Json::object({
                         {"n_max", Json::object({{"maximum", 10.5}})},
                         {"n_emin", Json::object({{"exclusiveMinimum", 5}})},
                         {"n_emax", Json::object({{"exclusiveMaximum", 5}})},
                         {"n_mul", Json::object({{"multipleOf", 3}})},
                         {"s_short", Json::object({{"minLength", 4}})},
                         {"s_long", Json::object({{"maxLength", 2}})},
                         {"a_short", Json::object({{"minItems", 2}})},
                         {"a_long", Json::object({{"maxItems", 1}})},
                         {"o_many", Json::object({{"maxProperties", 1}})},
                     })},
  })));
  ASSERT_TRUE(compiled.has_value());

  {
    const auto doc = make_document(Json::object({
        {"n_max", 12.25},
        {"n_emin", 5},
        {"n_emax", 5},
        {"n_mul", 7},
        {"s_short", "ab"},
        {"s_long", "abcd"},
        {"a_short", Json::array({1})},
        {"a_long", Json::array({1, 2})},
        {"o_many", Json::object({{"a", 1}, {"b", 2}})},
    }));
    const oascpp::ValidationResult result = compiled.value().validate(doc.root());
    ASSERT_EQ(result.error_count(), std::size_t{9});

    const auto find_err = [&](std::error_code code) -> const oascpp::ValidationError* {
      for (const oascpp::ValidationError& err : result.errors()) {
        if (err.code == code) {
          return &err;
        }
      }
      return nullptr;
    };

    const auto* e_max = find_err(oascpp::schema::SchemaError::numeric_maximum);
    ASSERT_NE(e_max, nullptr);
    EXPECT_EQ(e_max->expected, "<= 10.5");
    EXPECT_EQ(e_max->actual, "12.25");

    const auto* e_emin = find_err(oascpp::schema::SchemaError::numeric_exclusive_minimum);
    ASSERT_NE(e_emin, nullptr);
    EXPECT_EQ(e_emin->expected, "> 5");
    EXPECT_EQ(e_emin->actual, "5");

    const auto* e_emax = find_err(oascpp::schema::SchemaError::numeric_exclusive_maximum);
    ASSERT_NE(e_emax, nullptr);
    EXPECT_EQ(e_emax->expected, "< 5");
    EXPECT_EQ(e_emax->actual, "5");

    const auto* e_mul = find_err(oascpp::schema::SchemaError::numeric_multiple_of);
    ASSERT_NE(e_mul, nullptr);
    EXPECT_EQ(e_mul->expected, "multiple of 3");
    EXPECT_EQ(e_mul->actual, "7");

    const auto* e_smin = find_err(oascpp::schema::SchemaError::string_min_length);
    ASSERT_NE(e_smin, nullptr);
    EXPECT_EQ(e_smin->expected, "length >= 4");
    EXPECT_EQ(e_smin->actual, "2");

    const auto* e_smax = find_err(oascpp::schema::SchemaError::string_max_length);
    ASSERT_NE(e_smax, nullptr);
    EXPECT_EQ(e_smax->expected, "length <= 2");
    EXPECT_EQ(e_smax->actual, "4");

    const auto* e_amin = find_err(oascpp::schema::SchemaError::array_min_items);
    ASSERT_NE(e_amin, nullptr);
    EXPECT_EQ(e_amin->expected, "items >= 2");
    EXPECT_EQ(e_amin->actual, "1");

    const auto* e_amax = find_err(oascpp::schema::SchemaError::array_max_items);
    ASSERT_NE(e_amax, nullptr);
    EXPECT_EQ(e_amax->expected, "items <= 1");
    EXPECT_EQ(e_amax->actual, "2");

    const auto* e_omax = find_err(oascpp::schema::SchemaError::object_max_properties);
    ASSERT_NE(e_omax, nullptr);
    EXPECT_EQ(e_omax->expected, "properties <= 1");
    EXPECT_EQ(e_omax->actual, "2");
  }

  {
    const auto doc = make_document(Json::object({{"only_one", 1}}));
    const oascpp::ValidationResult result = compiled.value().validate(doc.root());
    ASSERT_EQ(result.error_count(), std::size_t{1});
    EXPECT_EQ(result.first_error_code(), oascpp::schema::SchemaError::object_min_properties);
    EXPECT_EQ(result.first_error()->keyword, "minProperties");
    EXPECT_EQ(result.first_error()->expected, "properties >= 2");
    EXPECT_EQ(result.first_error()->actual, "1");
  }
}
