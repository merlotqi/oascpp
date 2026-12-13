#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <oascpp/adapters/yaml_cpp.hpp>
#include <string>
#include <string_view>

#if OASCPP_HAS_YAML_CPP

TEST(OascppYamlCpp, parses_yaml_1_2_scalars) {
  const char* const k_scalars = R"(
quoted_true: "true"
quoted_num: "42"
quoted_null: 'null'
unquoted_true: true
unquoted_True: True
unquoted_TRUE: TRUE
unquoted_false: false
unquoted_False: False
unquoted_FALSE: FALSE
unquoted_null: null
unquoted_Null: Null
unquoted_NULL: NULL
unquoted_tilde: ~
empty_null:
signed_neg: -42
signed_pos: 123456789
unsigned_max: 18446744073709551615
real_val: 3.14
real_exp: -1.5e2
plain_str: oascpp
)";

  const oascpp::ParsedDocument doc = oascpp::adapters::yaml_cpp::parse(k_scalars);
  const oascpp::ValueView root = doc.root();
  ASSERT_TRUE(root.is_object());

  EXPECT_TRUE(root.find("quoted_true").is_string());
  EXPECT_EQ(root.find("quoted_true").as_string(), std::string_view("true"));
  EXPECT_TRUE(root.find("quoted_num").is_string());
  EXPECT_EQ(root.find("quoted_num").as_string(), std::string_view("42"));
  EXPECT_TRUE(root.find("quoted_null").is_string());
  EXPECT_EQ(root.find("quoted_null").as_string(), std::string_view("null"));

  EXPECT_TRUE(root.find("unquoted_true").is_boolean());
  EXPECT_TRUE(root.find("unquoted_true").as_boolean());
  EXPECT_TRUE(root.find("unquoted_True").is_boolean());
  EXPECT_TRUE(root.find("unquoted_True").as_boolean());
  EXPECT_TRUE(root.find("unquoted_TRUE").is_boolean());
  EXPECT_TRUE(root.find("unquoted_TRUE").as_boolean());

  EXPECT_TRUE(root.find("unquoted_false").is_boolean());
  EXPECT_FALSE(root.find("unquoted_false").as_boolean());
  EXPECT_TRUE(root.find("unquoted_False").is_boolean());
  EXPECT_FALSE(root.find("unquoted_False").as_boolean());
  EXPECT_TRUE(root.find("unquoted_FALSE").is_boolean());
  EXPECT_FALSE(root.find("unquoted_FALSE").as_boolean());

  EXPECT_TRUE(root.find("unquoted_null").is_null());
  EXPECT_TRUE(root.find("unquoted_Null").is_null());
  EXPECT_TRUE(root.find("unquoted_NULL").is_null());
  EXPECT_TRUE(root.find("unquoted_tilde").is_null());
  EXPECT_TRUE(root.find("empty_null").is_null());

  EXPECT_TRUE(root.find("signed_neg").is_integer());
  EXPECT_EQ(root.find("signed_neg").as_integer(), std::int64_t{-42});
  EXPECT_TRUE(root.find("signed_pos").is_integer());
  EXPECT_EQ(root.find("signed_pos").as_integer(), std::int64_t{123456789});

  const oascpp::ValueView umax = root.find("unsigned_max");
  EXPECT_TRUE(umax.is_integer());
  const oascpp::NumberView umax_num = umax.as_number();
  EXPECT_TRUE(umax_num.is_integer);
  EXPECT_TRUE(umax_num.is_unsigned);
  EXPECT_EQ(umax_num.as_unsigned, std::numeric_limits<std::uint64_t>::max());

  EXPECT_TRUE(root.find("real_val").is_real());
  EXPECT_DOUBLE_EQ(root.find("real_val").as_double(), 3.14);
  EXPECT_TRUE(root.find("real_exp").is_real());
  EXPECT_DOUBLE_EQ(root.find("real_exp").as_double(), -150.0);

  EXPECT_TRUE(root.find("plain_str").is_string());
  EXPECT_EQ(root.find("plain_str").as_string(), std::string_view("oascpp"));
}

TEST(OascppYamlCpp, parses_sequences_and_nested_mappings) {
  const char* const k_doc = R"(
openapi: "3.1.0"
info:
  title: Pet Store
  version: "1.0"
tags:
  - pets
  - store
  - 42
)";

  const oascpp::ParsedDocument doc = oascpp::adapters::yaml_cpp::parse(k_doc);
  const oascpp::ValueView root = doc.root();
  ASSERT_TRUE(root.is_object());
  EXPECT_EQ(root.size(), std::size_t{3});
  EXPECT_EQ(root.find("openapi").as_string(), std::string_view("3.1.0"));

  const oascpp::ValueView info = root.find("info");
  ASSERT_TRUE(info.is_object());
  EXPECT_EQ(info.find("title").as_string(), std::string_view("Pet Store"));
  EXPECT_EQ(info.find("version").as_string(), std::string_view("1.0"));

  const oascpp::ValueView tags = root.find("tags");
  ASSERT_TRUE(tags.is_array());
  ASSERT_EQ(tags.size(), std::size_t{3});
  EXPECT_EQ(tags.at(0).as_string(), std::string_view("pets"));
  EXPECT_EQ(tags.at(1).as_string(), std::string_view("store"));
  EXPECT_EQ(tags.at(2).as_integer(), std::int64_t{42});
}

TEST(OascppYamlCpp, expands_aliases) {
  const char* const k_alias = R"(
defaults: &def
  timeout: 30
  retries: 3
service:
  config: *def
)";

  const oascpp::ParsedDocument doc = oascpp::adapters::yaml_cpp::parse(k_alias);
  const oascpp::ValueView root = doc.root();
  ASSERT_TRUE(root.is_object());

  const oascpp::ValueView cfg = root.find("service").find("config");
  ASSERT_TRUE(cfg.is_object());
  EXPECT_EQ(cfg.find("timeout").as_integer(), std::int64_t{30});
  EXPECT_EQ(cfg.find("retries").as_integer(), std::int64_t{3});
}

TEST(OascppYamlCpp, rejects_exceeded_max_depth) {
  const char* const k_nested = "a:\n  b:\n    c:\n      d: 1\n";

  const oascpp::Result<oascpp::ParsedDocument> res = oascpp::adapters::yaml_cpp::try_parse(k_nested, 2);
  EXPECT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, oascpp::ErrorCode::parse_error);
  EXPECT_FALSE(res.error().message.empty());

  const oascpp::Result<oascpp::ParsedDocument> ok = oascpp::adapters::yaml_cpp::try_parse(k_nested, 4);
  EXPECT_TRUE(ok.has_value());
}

TEST(OascppYamlCpp, rejects_non_scalar_mapping_key) {
  const char* const k_complex_key = "? [a, b]\n: value\n";

  const oascpp::Result<oascpp::ParsedDocument> res = oascpp::adapters::yaml_cpp::try_parse(k_complex_key);
  EXPECT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, oascpp::ErrorCode::parse_error);
  EXPECT_FALSE(res.error().message.empty());
}

TEST(OascppYamlCpp, reports_invalid_yaml_syntax) {
  const oascpp::Result<oascpp::ParsedDocument> res = oascpp::adapters::yaml_cpp::try_parse("key: [unterminated");
  EXPECT_FALSE(res.has_value());
  EXPECT_EQ(res.error().code, oascpp::ErrorCode::parse_error);
  EXPECT_FALSE(res.error().message.empty());
}

TEST(OascppYamlCpp, load_schema_compiles_valid_and_reports_parse_error) {
  const oascpp::Result<oascpp::schema::Schema> loaded = oascpp::adapters::yaml_cpp::load_schema(R"(
type: integer
minimum: 1
)");
  ASSERT_TRUE(loaded.has_value());
  EXPECT_TRUE(loaded->valid());

  const oascpp::ParsedDocument ok_instance = oascpp::adapters::yaml_cpp::parse("42");
  EXPECT_TRUE(loaded->validate(ok_instance.root()).ok());

  const oascpp::ParsedDocument bad_instance = oascpp::adapters::yaml_cpp::parse("0");
  EXPECT_FALSE(loaded->validate(bad_instance.root()).ok());

  const oascpp::Result<oascpp::schema::Schema> parse_failed =
      oascpp::adapters::yaml_cpp::load_schema("key: [unterminated");
  ASSERT_FALSE(parse_failed.has_value());
  EXPECT_EQ(parse_failed.error().code, oascpp::ErrorCode::parse_error);
}

TEST(OascppYamlCpp, load_openapi_compiles_valid_and_reports_errors) {
  const oascpp::Result<oascpp::openapi::Document> loaded = oascpp::adapters::yaml_cpp::load_openapi(R"(
openapi: "3.1.0"
info:
  title: Pets
  version: "1.0"
paths: {}
)");
  ASSERT_TRUE(loaded.has_value());
  EXPECT_TRUE(loaded->valid());
  EXPECT_EQ(loaded->spec_version(), oascpp::openapi::SpecVersion::openapi_3_1);
  EXPECT_EQ(loaded->info().title, "Pets");

  const oascpp::Result<oascpp::openapi::Document> parse_failed =
      oascpp::adapters::yaml_cpp::load_openapi("key: [unterminated");
  ASSERT_FALSE(parse_failed.has_value());
  EXPECT_EQ(parse_failed.error().code, oascpp::ErrorCode::parse_error);

  const oascpp::Result<oascpp::openapi::Document> compile_failed = oascpp::adapters::yaml_cpp::load_openapi(R"(
openapi: "2.0"
info:
  title: Old
  version: "1.0"
paths: {}
)");
  ASSERT_FALSE(compile_failed.has_value());
  EXPECT_NE(compile_failed.error().code, oascpp::ErrorCode::none);
  EXPECT_NE(compile_failed.error().code, oascpp::ErrorCode::parse_error);
}

#else

TEST(OascppYamlCpp, header_compiles_cleanly_without_yaml_cpp) {
  EXPECT_EQ(OASCPP_HAS_YAML_CPP, 0);
}

#endif  // OASCPP_HAS_YAML_CPP
