#include <gtest/gtest.h>

#include <atomic>
#include <oascpp/error.hpp>
#include <oascpp/regex/std.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/pattern.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <thread>
#include <vector>

#include "json_dsl.hpp"

namespace {

namespace js = oascpp::schema;
namespace re = oascpp::regex;
using oascpp::ValidationStatus;
using oascpp_test::Json;
using oascpp_test::make_document;

[[nodiscard]] js::Schema compile_or_fail(const Json& schema_json) {
  auto compiled = js::Schema::compile(make_document(schema_json));
  EXPECT_TRUE(compiled.has_value());
  return compiled.has_value() ? compiled.value() : js::Schema();
}

TEST(OascppFormatsRegex, std_regex_matcher_matches_substrings) {
  const auto matcher = re::make_std_matcher();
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
  EXPECT_TRUE(checker("uri", "https://[::1]/a"));
  EXPECT_FALSE(checker("uri", "/relative/path"));
  EXPECT_FALSE(checker("uri", "https://[::1"));
  EXPECT_FALSE(checker("uri", "https://example.com/###"));
  EXPECT_FALSE(checker("uri", "https://example.com/%zz"));
  EXPECT_TRUE(checker("uri-reference", "/relative/path"));
  EXPECT_TRUE(checker("json-pointer", "/foo/0/~1bar"));
  EXPECT_FALSE(checker("json-pointer", "no-leading-slash"));
  EXPECT_TRUE(checker("relative-json-pointer", "1/foo/0"));
  EXPECT_TRUE(checker("relative-json-pointer", "0#"));
  EXPECT_FALSE(checker("relative-json-pointer", "/foo"));
  EXPECT_FALSE(checker("unknown-custom-format", "anything"));
}

TEST(OascppFormatsRegex, default_format_evaluator_preserves_unsupported_formats) {
  const auto evaluator = js::make_default_format_evaluator();
  EXPECT_EQ(evaluator("email", make_document(Json("user@example.com")).root()), js::FormatResult::valid);
  EXPECT_EQ(evaluator("email", make_document(Json("not-an-email")).root()), js::FormatResult::invalid);
  EXPECT_EQ(evaluator("idn-hostname", make_document(Json("münchen.de")).root()), js::FormatResult::unsupported);
  EXPECT_EQ(evaluator("iri", make_document(Json("https://münchen.de")).root()), js::FormatResult::unsupported);
  EXPECT_EQ(evaluator("unknown-custom-format", make_document(Json("anything")).root()), js::FormatResult::invalid);
  EXPECT_EQ(evaluator("int32", make_document(Json(2147483647LL)).root()), js::FormatResult::valid);
  EXPECT_EQ(evaluator("int32", make_document(Json(2147483648LL)).root()), js::FormatResult::invalid);
  oascpp::DocumentBuilder unsigned_builder;
  static_cast<void>(unsigned_builder.make_unsigned(42));
  const oascpp::ParsedDocument unsigned_document = unsigned_builder.finish();
  EXPECT_EQ(evaluator("int32", unsigned_document.root()), js::FormatResult::valid);
  EXPECT_EQ(evaluator("int64", unsigned_document.root()), js::FormatResult::valid);
  EXPECT_EQ(evaluator("double", make_document(Json(1.5)).root()), js::FormatResult::valid);
}

TEST(OascppFormatsRegex, format_assertion_rejects_unknown_and_marks_idn_incomplete) {
  const auto unknown_schema = compile_or_fail(Json::object({{"type", "string"}, {"format", "custom"}}));
  const auto unknown_result =
      unknown_schema.validate(make_document(Json("anything")).root(), js::make_format_validation_options());
  EXPECT_FALSE(unknown_result.ok());
  EXPECT_EQ(unknown_result.status(), ValidationStatus::invalid);
  EXPECT_EQ(unknown_result.first_error_code(), oascpp::schema::SchemaError::string_format);

  const auto idn_schema = compile_or_fail(Json::object({{"type", "string"}, {"format", "idn-hostname"}}));
  const auto idn_result =
      idn_schema.validate(make_document(Json("münchen.de")).root(), js::make_format_validation_options());
  EXPECT_FALSE(idn_result.ok());
  EXPECT_EQ(idn_result.status(), ValidationStatus::incomplete);
}

TEST(OascppFormatsRegex, format_assertion_validates_openapi_numeric_formats) {
  const auto schema = compile_or_fail(Json::object({{"type", "integer"}, {"format", "int32"}}));
  const auto opts = js::make_format_validation_options();

  EXPECT_TRUE(schema.validate(make_document(Json(2147483647LL)).root(), opts).ok());
  const auto too_large = schema.validate(make_document(Json(2147483648LL)).root(), opts);
  EXPECT_FALSE(too_large.ok());
  EXPECT_EQ(too_large.first_error_code(), oascpp::schema::SchemaError::string_format);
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

TEST(OascppFormatsRegex, format_validation_options_enforces_format_and_uses_default_pattern_engine) {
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
  const auto valid_res = schema.validate(valid_email_doc.root(), opts);
  EXPECT_TRUE(valid_res.ok());
  EXPECT_TRUE(valid_res.complete());
  EXPECT_EQ(valid_res.status(), ValidationStatus::valid);
}

TEST(OascppFormatsRegex, compiled_schema_patterns_collects_and_deduplicates) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code1", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                         {"code2", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                         {"slug", Json::object({{"type", "string"}, {"pattern", "^[a-z0-9-]+$"}})},
                     })},
      {"patternProperties", Json::object({
                                {"^x-", Json::object({{"type", "string"}, {"pattern", "^[0-9]+$"}})},
                            })},
  }));

  const std::vector<std::string_view> patterns = schema.compiled().patterns();
  ASSERT_EQ(patterns.size(), 4u);
  EXPECT_EQ(patterns[0], "^[0-9]+$");
  EXPECT_EQ(patterns[1], "^[A-Z]{3}-[0-9]{2}$");
  EXPECT_EQ(patterns[2], "^[a-z0-9-]+$");
  EXPECT_EQ(patterns[3], "^x-");
}

TEST(OascppFormatsRegex, precompiled_std_regex_table_matches_invalid_and_fallback) {
  const re::CompiledStdTable table(
      std::vector<std::string_view>{"^[A-Z]{3}-[0-9]{2}$", "[unclosed", "^[A-Z]{3}-[0-9]{2}$"});
  EXPECT_EQ(table.size(), 2u);
  EXPECT_TRUE(table.match("^[A-Z]{3}-[0-9]{2}$", "ABC-42"));
  EXPECT_FALSE(table.match("^[A-Z]{3}-[0-9]{2}$", "abc-42"));
  EXPECT_FALSE(table.match("[unclosed", "anything"));
  // Pattern absent from the precompiled table falls back to on-demand compilation.
  EXPECT_TRUE(table.match("^fallback-[0-9]+$", "fallback-7"));
  EXPECT_FALSE(table.match("^fallback-[0-9]+$", "fallback-x"));
}

TEST(OascppFormatsRegex, precompiled_strict_options_validates_concurrently) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"email", Json::object({{"type", "string"}, {"format", "email"}})},
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                         {"slug", Json::object({{"type", "string"}, {"pattern", "^[a-z0-9-]+$"}})},
                     })},
      {"patternProperties", Json::object({
                                {"^x-", Json::object({{"type", "string"}, {"pattern", "^[0-9]+$"}})},
                            })},
      {"required", Json::array({"email", "code", "slug"})},
  }));

  const js::ValidationOptions opts = js::make_strict_validation_options(schema.compiled());
  const auto valid_doc = make_document(Json::object({
      {"email", "user@example.com"},
      {"code", "ABC-42"},
      {"slug", "hello-world-1"},
      {"x-trace", "12345"},
  }));
  const auto invalid_doc = make_document(Json::object({
      {"email", "user@example.com"},
      {"code", "ABC-42"},
      {"slug", "hello-world-1"},
      {"x-trace", "not-digits"},
  }));

  std::atomic<int> failures{0};
  std::vector<std::thread> workers;
  workers.reserve(4);
  for (int t = 0; t < 4; ++t) {
    workers.emplace_back([&]() {
      for (int i = 0; i < 200; ++i) {
        if (!schema.validate(valid_doc.root(), opts).ok()) {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
        const auto bad = schema.validate(invalid_doc.root(), opts);
        if (bad.ok() || bad.first_error_code() != oascpp::schema::SchemaError::string_pattern) {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }
  for (std::thread& worker : workers) {
    worker.join();
  }
  EXPECT_EQ(failures.load(), 0);
}

}  // namespace
