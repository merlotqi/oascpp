#include <gtest/gtest.h>

#include <oascpp/error.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <oascpp/schema/std_regex.hpp>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
using oascpp::ValidationStatus;
using oascpp_test::Json;
using oascpp_test::make_document;

[[nodiscard]] js::Schema compile_or_fail(const Json& schema_json) {
  auto compiled = js::Schema::compile(make_document(schema_json));
  EXPECT_TRUE(compiled.has_value());
  return compiled.has_value() ? compiled.value() : js::Schema();
}

TEST(OascppFormatsRegex, std_regex_matcher_matches_substrings) {
  const auto matcher = js::make_std_regex_matcher();
  EXPECT_TRUE(matcher("^[a-z]+$", "hello"));
  EXPECT_FALSE(matcher("^[a-z]+$", "Hello123"));
  EXPECT_TRUE(matcher("bar", "foobarbaz"));
}

TEST(OascppFormatsRegex, default_format_checker_validates_standard_formats) {
  const auto checker = js::make_default_format_checker();
  EXPECT_TRUE(checker("date", "2026-12-10"));
  EXPECT_FALSE(checker("date", "2026-02-30"));
  EXPECT_TRUE(checker("date-time", "2026-12-10T06:30:00Z"));
  EXPECT_FALSE(checker("date-time", "2026-12-10 06:30:00"));
  EXPECT_TRUE(checker("time", "06:30:00+08:00"));
  EXPECT_TRUE(checker("duration", "P3Y6M4DT12H30M5S"));
  EXPECT_FALSE(checker("duration", "P"));
  EXPECT_TRUE(checker("email", "user@example.com"));
  EXPECT_FALSE(checker("email", "not-an-email"));
  EXPECT_TRUE(checker("hostname", "example.com"));
  EXPECT_FALSE(checker("hostname", "-bad.example.com"));
  EXPECT_TRUE(checker("ipv4", "192.168.1.1"));
  EXPECT_FALSE(checker("ipv4", "999.1.1.1"));
  EXPECT_TRUE(checker("ipv6", "2001:db8::1"));
  EXPECT_FALSE(checker("ipv6", "2001:::1"));
  EXPECT_TRUE(checker("uuid", "550e8400-e29b-41d4-a716-446655440000"));
  EXPECT_FALSE(checker("uuid", "not-a-uuid"));
  EXPECT_TRUE(checker("uri", "https://example.com/a/b?c=1#d"));
  EXPECT_FALSE(checker("uri", "/relative/path"));
  EXPECT_TRUE(checker("uri-reference", "/relative/path"));
  EXPECT_TRUE(checker("json-pointer", "/foo/0/~1bar"));
  EXPECT_FALSE(checker("json-pointer", "no-leading-slash"));
  EXPECT_TRUE(checker("relative-json-pointer", "1/foo/0"));
  EXPECT_TRUE(checker("relative-json-pointer", "0#"));
  EXPECT_FALSE(checker("relative-json-pointer", "/foo"));
  EXPECT_TRUE(checker("unknown-custom-format", "anything"));
}

TEST(OascppFormatsRegex, strict_validation_options_enforces_format_and_pattern) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"email", Json::object({{"type", "string"}, {"format", "email"}})},
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
      {"required", Json::array({"email", "code"})},
  }));

  const auto opts = js::make_strict_validation_options();

  const auto valid_doc = make_document(Json::object({{"email", "user@example.com"}, {"code", "ABC-42"}}));
  const auto valid_res = schema.validate(valid_doc.root(), opts);
  EXPECT_TRUE(valid_res.ok());
  EXPECT_EQ(valid_res.status(), ValidationStatus::valid);

  const auto bad_email_doc = make_document(Json::object({{"email", "not-an-email"}, {"code", "ABC-42"}}));
  const auto bad_email_res = schema.validate(bad_email_doc.root(), opts);
  EXPECT_FALSE(bad_email_res.ok());
  EXPECT_EQ(bad_email_res.status(), ValidationStatus::invalid);
  EXPECT_EQ(bad_email_res.first_error_code(), oascpp::schema::SchemaError::string_format);

  const auto bad_pattern_doc = make_document(Json::object({{"email", "user@example.com"}, {"code", "abc-42"}}));
  const auto bad_pattern_res = schema.validate(bad_pattern_doc.root(), opts);
  EXPECT_FALSE(bad_pattern_res.ok());
  EXPECT_EQ(bad_pattern_res.status(), ValidationStatus::invalid);
  EXPECT_EQ(bad_pattern_res.first_error_code(), oascpp::schema::SchemaError::string_pattern);
}

TEST(OascppFormatsRegex, format_validation_options_enforces_format_and_marks_pattern_incomplete) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"email", Json::object({{"type", "string"}, {"format", "email"}})},
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
      {"required", Json::array({"email", "code"})},
  }));

  const auto opts = js::make_format_validation_options();

  const auto bad_email_doc = make_document(Json::object({{"email", "not-an-email"}, {"code", "ABC-42"}}));
  const auto bad_email_res = schema.validate(bad_email_doc.root(), opts);
  EXPECT_FALSE(bad_email_res.ok());
  EXPECT_EQ(bad_email_res.status(), ValidationStatus::invalid);
  EXPECT_EQ(bad_email_res.first_error_code(), oascpp::schema::SchemaError::string_format);

  const auto valid_email_doc = make_document(Json::object({{"email", "user@example.com"}, {"code", "ABC-42"}}));
  const auto incomplete_res = schema.validate(valid_email_doc.root(), opts);
  EXPECT_FALSE(incomplete_res.ok());
  EXPECT_FALSE(incomplete_res.complete());
  EXPECT_EQ(incomplete_res.status(), ValidationStatus::incomplete);
}

}  // namespace
