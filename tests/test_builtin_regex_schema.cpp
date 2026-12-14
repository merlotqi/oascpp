#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <oascpp/schema/builtin_regex.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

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

[[nodiscard]] bool builtin_supports(std::string_view pattern) {
  return js::detail::compile_regex(pattern).status == js::detail::RegexCompileStatus::ok;
}

}  // namespace

TEST(OascppBuiltinRegex, differential_ascii_corpus_matches_std_regex) {
  const auto builtin = js::make_builtin_regex_matcher();
  const auto standard = js::make_std_regex_matcher();
  const std::vector<std::string> patterns = {
      "^[a-z]+$", "^[A-Z]{3}-[0-9]{2}$", "a|b",    "^(foo|bar)+$", "\\bword\\b", "[^0-9]+",    "^[a-c]{2,4}$",
      "^a*$",     "^\\d+\\.\\d+$",       "^\\s*$", "colou?r",      "x{0,2}y",    "^[\\w.-]+$",
  };
  const std::vector<std::string> candidates = {
      "",     "a",           "ab",    "abc", "ABC-42",  "abc-42", "foo",  "foobar", "barfoo",
      "word", "a word here", "wordy", "123", "12.5",    "12.",    "aaaa", "aa",     "A",
      "-",    "abc123",      " ",     "\t",  "colou r", "xy",     "xxxy", "x-y",
  };

  std::size_t compared = 0;
  for (const std::string& pattern : patterns) {
    if (!builtin_supports(pattern)) {
      continue;
    }
    for (const std::string& candidate : candidates) {
      EXPECT_EQ(builtin(pattern, candidate), standard(pattern, candidate))
          << "pattern=" << pattern << " candidate=" << candidate;
      ++compared;
    }
  }
  EXPECT_GT(compared, std::size_t{100});
}

TEST(OascppBuiltinRegex, matches_code_points_where_std_regex_matches_bytes) {
  const auto builtin = js::make_builtin_regex_matcher();
  const auto standard = js::make_std_regex_matcher();
  const std::string e_acute("\xC3\xA9");
  const std::string e_acute_upper("\xC3\x89");
  const std::string line_separator("\xE2\x80\xA8");
  const std::string arabic_indic_three("\xD9\xA3");

  // std::regex sees two bytes where the text has one code point.
  EXPECT_TRUE(builtin("^.$", e_acute));
  EXPECT_FALSE(standard("^.$", e_acute));
  EXPECT_FALSE(builtin("^.$", line_separator));
  EXPECT_TRUE(builtin("^\\p{L}+$", e_acute));
  EXPECT_TRUE(builtin("^\\p{Lu}$", e_acute_upper));
  EXPECT_FALSE(builtin("^\\p{Lu}$", e_acute));
  EXPECT_TRUE(builtin("^\\p{Nd}+$", arabic_indic_three));
  EXPECT_FALSE(builtin("^\\p{Nd}+$", e_acute));
}

TEST(OascppBuiltinRegex, unsupported_patterns_are_reported_and_delegated) {
  const std::vector<std::string_view> patterns = {"^(?=.*[0-9]).{8,}$", "(a)\\1", "^[a-z]+$"};
  const js::CompiledBuiltinRegexTable table(patterns);

  const std::vector<std::string> unsupported = table.unsupported_patterns();
  ASSERT_EQ(unsupported.size(), std::size_t{2});
  EXPECT_EQ(unsupported[0], "^(?=.*[0-9]).{8,}$");
  EXPECT_EQ(unsupported[1], "(a)\\1");

  // Without a fallback an unsupported pattern must not silently mean "matches nothing".
  EXPECT_FALSE(table.match("^(?=.*[0-9]).{8,}$", "abcdefg1"));

  const auto fallback = js::make_std_regex_matcher();
  EXPECT_TRUE(table.match_with("^(?=.*[0-9]).{8,}$", "abcdefg1", fallback));
  EXPECT_FALSE(table.match_with("^(?=.*[0-9]).{8,}$", "abcdefgh", fallback));

  // A lookaround pattern is legal ECMA-262 even though the engine cannot run it.
  EXPECT_TRUE(js::is_valid_builtin_regex("^(?=a)b$"));
  EXPECT_TRUE(js::is_valid_builtin_regex("^[a-z]+$"));
  EXPECT_FALSE(js::is_valid_builtin_regex("[unclosed"));
  EXPECT_FALSE(js::is_valid_builtin_regex("a{2,1}"));
  EXPECT_FALSE(js::is_valid_builtin_regex("\\p{NoSuchProperty}"));
}

TEST(OascppBuiltinRegex, validates_patterns_and_pattern_properties_end_to_end) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
      {"patternProperties", Json::object({
                                {"^x-[a-z]+$", Json::object({{"type", "integer"}})},
                            })},
  }));
  const auto options = js::make_builtin_validation_options(schema.compiled());

  const auto valid_doc = make_document(Json::object({{"code", "ABC-42"}, {"x-tag", 7}}));
  const auto valid_res = schema.validate(valid_doc.root(), options);
  EXPECT_TRUE(valid_res.ok());
  EXPECT_EQ(valid_res.status(), ValidationStatus::valid);

  const auto bad_code_doc = make_document(Json::object({{"code", "abc-42"}, {"x-tag", 7}}));
  const auto bad_code_res = schema.validate(bad_code_doc.root(), options);
  EXPECT_FALSE(bad_code_res.ok());
  EXPECT_EQ(bad_code_res.first_error_code(), js::SchemaError::string_pattern);

  const auto bad_member_doc = make_document(Json::object({{"code", "ABC-42"}, {"x-tag", "7"}}));
  const auto bad_member_res = schema.validate(bad_member_doc.root(), options);
  EXPECT_FALSE(bad_member_res.ok());
  EXPECT_EQ(bad_member_res.status(), ValidationStatus::invalid);
}

TEST(OascppBuiltinRegex, builtin_and_std_options_agree_on_a_schema) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
  }));
  const auto std_options = js::make_strict_validation_options(schema.compiled());
  const auto builtin_options = js::make_builtin_validation_options(schema.compiled());

  const std::vector<Json> documents = {
      Json::object({{"code", "ABC-42"}}),
      Json::object({{"code", "abc-42"}}),
      Json::object({}),
  };
  for (const Json& document : documents) {
    const auto doc = make_document(document);
    const auto std_res = schema.validate(doc.root(), std_options);
    const auto builtin_res = schema.validate(doc.root(), builtin_options);
    EXPECT_EQ(std_res.status(), builtin_res.status());
    EXPECT_EQ(std_res.complete(), builtin_res.complete());
  }
}

TEST(OascppBuiltinRegex, precompiled_matcher_reused_across_schemas) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[a-z]+$"}})},
                     })},
  }));
  const auto matcher = js::make_builtin_regex_matcher(schema.compiled());
  EXPECT_TRUE(matcher("^[a-z]+$", "abc"));
  EXPECT_FALSE(matcher("^[a-z]+$", "ABC"));

  // A pattern that is not in the table is compiled on demand instead of reported as a
  // non-match, so one matcher can serve several schemas.
  EXPECT_TRUE(matcher("^zzz$", "zzz"));
  EXPECT_FALSE(matcher("^zzz$", "yyy"));
  EXPECT_FALSE(matcher("^(?=a)b$", "ab"));
}

TEST(OascppBuiltinRegex, precompiled_matcher_is_thread_safe) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
  }));
  const auto options = js::make_builtin_validation_options(schema.compiled());
  const auto doc = make_document(Json::object({{"code", "ABC-42"}}));

  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  threads.reserve(4);
  for (int thread_index = 0; thread_index < 4; ++thread_index) {
    threads.emplace_back([&schema, &options, &doc, &failures] {
      for (int iteration = 0; iteration < 200; ++iteration) {
        if (!schema.validate(doc.root(), options).ok()) {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
  EXPECT_EQ(failures.load(), 0);
}

TEST(OascppBuiltinRegex, pathological_patterns_stay_fast) {
  const std::vector<std::string_view> patterns = {"(a+)+$", "(a|aa)+$", "^(a*)*$", "a+$"};
  const js::CompiledBuiltinRegexTable table(patterns);
  const std::string candidate = std::string(4096, 'a') + "!";

  const auto start = std::chrono::steady_clock::now();
  for (const std::string_view pattern : patterns) {
    EXPECT_FALSE(table.match(pattern, candidate)) << "pattern=" << pattern;
  }
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
  EXPECT_LT(elapsed.count(), 500);
}

TEST(OascppBuiltinRegex, tables_agree_on_schema_patterns) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{4}$"}})},
                         {"slug", Json::object({{"type", "string"}, {"pattern", "^[a-z0-9]+(?:-[a-z0-9]+)*$"}})},
                         {"phone", Json::object({{"type", "string"}, {"pattern", "^\\+[1-9][0-9]{7,14}$"}})},
                     })},
  }));
  const js::CompiledStdRegexTable std_table(schema.compiled());
  const js::CompiledBuiltinRegexTable builtin_table(schema.compiled());
  ASSERT_EQ(std_table.size(), builtin_table.size());

  const std::vector<std::string> candidates = {
      "ORD-2026", "ord-2026", "fast-hot-path-v1", "Fast-Hot", "+14155550199", "14155550199", ""};
  for (const std::string_view pattern : schema.compiled().patterns()) {
    for (const std::string& candidate : candidates) {
      EXPECT_EQ(builtin_table.match(pattern, candidate), std_table.match(pattern, candidate))
          << "pattern=" << pattern << " candidate=" << candidate;
    }
  }
}

TEST(OascppBuiltinRegex, builtin_format_checker_accepts_lookahead) {
  const auto checker = js::make_default_format_checker(js::is_valid_builtin_regex);
  EXPECT_TRUE(checker("regex", "^(?=a)b$"));
  EXPECT_TRUE(checker("regex", "^[a-z]+$"));
  EXPECT_FALSE(checker("regex", "("));
  EXPECT_TRUE(checker("date", "2026-12-10"));
}

TEST(OascppBuiltinRegex, default_options_still_mark_patterns_incomplete) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
  }));
  const auto doc = make_document(Json::object({{"code", "ABC-42"}}));
  const auto res = schema.validate(doc.root());
  EXPECT_FALSE(res.complete());
  EXPECT_EQ(res.status(), ValidationStatus::incomplete);
}
