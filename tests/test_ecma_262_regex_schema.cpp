#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <oascpp/schema/ecma_262_regex.hpp>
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

[[nodiscard]] bool ecma_262_supports(std::string_view pattern) {
  return js::detail::compile_regex(pattern).status == js::detail::RegexCompileStatus::ok;
}

}  // namespace

TEST(OascppEcma262Regex, differential_ascii_corpus_matches_std_regex) {
  const auto ecma_262 = js::make_ecma_262_regex_matcher();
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
    if (!ecma_262_supports(pattern)) {
      continue;
    }
    for (const std::string& candidate : candidates) {
      EXPECT_EQ(ecma_262(pattern, candidate), standard(pattern, candidate))
          << "pattern=" << pattern << " candidate=" << candidate;
      ++compared;
    }
  }
  EXPECT_GT(compared, std::size_t{100});
}

TEST(OascppEcma262Regex, matches_code_points_where_std_regex_matches_bytes) {
  const auto ecma_262 = js::make_ecma_262_regex_matcher();
  const auto standard = js::make_std_regex_matcher();
  const std::string e_acute("\xC3\xA9");
  const std::string e_acute_upper("\xC3\x89");
  const std::string line_separator("\xE2\x80\xA8");
  const std::string arabic_indic_three("\xD9\xA3");

  // std::regex sees two bytes where the text has one code point.
  EXPECT_TRUE(ecma_262("^.$", e_acute));
  EXPECT_FALSE(standard("^.$", e_acute));
  EXPECT_FALSE(ecma_262("^.$", line_separator));
  EXPECT_TRUE(ecma_262("^\\p{L}+$", e_acute));
  EXPECT_TRUE(ecma_262("^\\p{Lu}$", e_acute_upper));
  EXPECT_FALSE(ecma_262("^\\p{Lu}$", e_acute));
  EXPECT_TRUE(ecma_262("^\\p{Nd}+$", arabic_indic_three));
  EXPECT_FALSE(ecma_262("^\\p{Nd}+$", e_acute));
  EXPECT_TRUE(ecma_262("^\\p{digit}+$", arabic_indic_three));
}

TEST(OascppEcma262Regex, unsupported_patterns_are_reported_and_delegated) {
  const std::vector<std::string_view> patterns = {"^(?=.*[0-9]).{8,}$", "(a)\\1", "^[a-z]+$"};
  const js::CompiledEcma262RegexTable table(patterns);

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
  EXPECT_TRUE(js::is_valid_ecma_262_regex("^(?=a)b$"));
  EXPECT_TRUE(js::is_valid_ecma_262_regex("^[a-z]+$"));
  EXPECT_FALSE(js::is_valid_ecma_262_regex("[unclosed"));
  EXPECT_FALSE(js::is_valid_ecma_262_regex("a{2,1}"));
  EXPECT_FALSE(js::is_valid_ecma_262_regex("\\p{NoSuchProperty}"));
  EXPECT_FALSE(js::is_valid_ecma_262_regex("\\a"));
}

TEST(OascppEcma262Regex, validates_patterns_and_pattern_properties_end_to_end) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
      {"patternProperties", Json::object({
                                {"^x-[a-z]+$", Json::object({{"type", "integer"}})},
                            })},
  }));
  const auto options = js::make_ecma_262_validation_options(schema.compiled());
  EXPECT_TRUE(static_cast<bool>(options.pattern_matcher));
  EXPECT_TRUE(static_cast<bool>(options.pattern_evaluator));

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

TEST(OascppEcma262Regex, ecma_262_and_std_options_agree_on_a_schema) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
  }));
  js::ValidationOptions std_options;
  std_options.pattern_matcher = js::make_std_regex_matcher(schema.compiled());
  const auto ecma_262_options = js::make_ecma_262_validation_options(schema.compiled());

  const std::vector<Json> documents = {
      Json::object({{"code", "ABC-42"}}),
      Json::object({{"code", "abc-42"}}),
      Json::object({}),
  };
  for (const Json& document : documents) {
    const auto doc = make_document(document);
    const auto std_res = schema.validate(doc.root(), std_options);
    const auto ecma_262_res = schema.validate(doc.root(), ecma_262_options);
    EXPECT_EQ(std_res.status(), ecma_262_res.status());
    EXPECT_EQ(std_res.complete(), ecma_262_res.complete());
  }
}

TEST(OascppEcma262Regex, precompiled_matcher_reused_across_schemas) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[a-z]+$"}})},
                     })},
  }));
  const auto matcher = js::make_ecma_262_regex_matcher(schema.compiled());
  EXPECT_TRUE(matcher("^[a-z]+$", "abc"));
  EXPECT_FALSE(matcher("^[a-z]+$", "ABC"));

  // A pattern that is not in the table is compiled on demand instead of reported as a
  // non-match, so one matcher can serve several schemas.
  EXPECT_TRUE(matcher("^zzz$", "zzz"));
  EXPECT_FALSE(matcher("^zzz$", "yyy"));
  EXPECT_FALSE(matcher("^(?=a)b$", "ab"));
}

TEST(OascppEcma262Regex, precompiled_matcher_is_thread_safe) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
  }));
  const auto options = js::make_ecma_262_validation_options(schema.compiled());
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

TEST(OascppEcma262Regex, pathological_patterns_stay_fast) {
  const std::vector<std::string_view> patterns = {"(a+)+$", "(a|aa)+$", "^(a*)*$", "a+$"};
  const js::CompiledEcma262RegexTable table(patterns);
  const std::string candidate = std::string(4096, 'a') + "!";

  const auto start = std::chrono::steady_clock::now();
  for (const std::string_view pattern : patterns) {
    EXPECT_FALSE(table.match(pattern, candidate)) << "pattern=" << pattern;
  }
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
  EXPECT_LT(elapsed.count(), 500);
}

TEST(OascppEcma262Regex, tables_agree_on_schema_patterns) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{4}$"}})},
                         {"slug", Json::object({{"type", "string"}, {"pattern", "^[a-z0-9]+(?:-[a-z0-9]+)*$"}})},
                         {"phone", Json::object({{"type", "string"}, {"pattern", "^\\+[1-9][0-9]{7,14}$"}})},
                     })},
  }));
  const js::CompiledStdRegexTable std_table(schema.compiled());
  const js::CompiledEcma262RegexTable ecma_262_table(schema.compiled());
  ASSERT_EQ(std_table.size(), ecma_262_table.size());

  const std::vector<std::string> candidates = {
      "ORD-2026", "ord-2026", "fast-hot-path-v1", "Fast-Hot", "+14155550199", "14155550199", ""};
  for (const std::string_view pattern : schema.compiled().patterns()) {
    for (const std::string& candidate : candidates) {
      EXPECT_EQ(ecma_262_table.match(pattern, candidate), std_table.match(pattern, candidate))
          << "pattern=" << pattern << " candidate=" << candidate;
    }
  }
}

TEST(OascppEcma262Regex, ecma_262_format_checker_accepts_lookahead) {
  const auto checker = js::make_default_format_checker(js::is_valid_ecma_262_regex);
  EXPECT_TRUE(checker("regex", "^(?=a)b$"));
  EXPECT_TRUE(checker("regex", "^[a-z]+$"));
  EXPECT_FALSE(checker("regex", "("));
  EXPECT_FALSE(checker("regex", "\\a"));
  EXPECT_TRUE(checker("date", "2026-12-10"));
}

TEST(OascppEcma262Regex, default_options_use_the_ecma_262_engine) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}-[0-9]{2}$"}})},
                     })},
  }));
  const auto valid_doc = make_document(Json::object({{"code", "ABC-42"}}));
  const auto valid = schema.validate(valid_doc.root());
  EXPECT_TRUE(valid.complete());
  EXPECT_EQ(valid.status(), ValidationStatus::valid);

  const auto invalid_doc = make_document(Json::object({{"code", "abc-42"}}));
  const auto invalid = schema.validate(invalid_doc.root());
  EXPECT_TRUE(invalid.complete());
  EXPECT_EQ(invalid.status(), ValidationStatus::invalid);
  EXPECT_EQ(invalid.first_error_code(), js::SchemaError::string_pattern);
}

TEST(OascppEcma262Regex, unsupported_pattern_is_incomplete_without_a_pattern_error) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "string"},
      {"pattern", "^(?=a)a$"},
  }));
  const js::ValidationOptions options;
  const auto doc = make_document(Json("ab"));
  const auto res = schema.validate(doc.root(), options);

  EXPECT_FALSE(res.complete());
  EXPECT_EQ(res.status(), ValidationStatus::incomplete);
  EXPECT_TRUE(res.errors().empty());
}

TEST(OascppEcma262Regex, unavailable_pattern_properties_do_not_create_false_additional_property_errors) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"patternProperties", Json::object({{"^(?=x)x+$", Json::object({{"type", "integer"}})}})},
      {"additionalProperties", false},
  }));
  const auto options = js::make_ecma_262_validation_options(schema.compiled());
  const auto doc = make_document(Json::object({{"xname", 1}}));
  const auto res = schema.validate(doc.root(), options);

  EXPECT_FALSE(res.complete());
  EXPECT_EQ(res.status(), ValidationStatus::incomplete);
  EXPECT_TRUE(res.errors().empty());
}

TEST(OascppEcma262Regex, empty_pattern_properties_do_not_disable_additional_properties) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"patternProperties", Json::object({})},
      {"additionalProperties", false},
  }));
  const auto options = js::make_ecma_262_validation_options(schema.compiled());
  const auto doc = make_document(Json::object({{"unknown", 1}}));
  const auto res = schema.validate(doc.root(), options);

  EXPECT_TRUE(res.complete());
  EXPECT_EQ(res.status(), ValidationStatus::invalid);
}

TEST(OascppEcma262Regex, fallback_evaluator_resolves_unsupported_patterns) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "string"},
      {"pattern", "^(?=a)a$"},
  }));
  const auto options =
      js::make_ecma_262_validation_options(schema.compiled(), js::make_std_regex_matcher());

  const auto matching_doc = make_document(Json("a"));
  const auto matching = schema.validate(matching_doc.root(), options);
  EXPECT_TRUE(matching.complete());
  EXPECT_EQ(matching.status(), ValidationStatus::valid);

  const auto failing_doc = make_document(Json("b"));
  const auto failing = schema.validate(failing_doc.root(), options);
  EXPECT_TRUE(failing.complete());
  EXPECT_EQ(failing.status(), ValidationStatus::invalid);
  EXPECT_EQ(failing.first_error_code(), js::SchemaError::string_pattern);
}

TEST(OascppEcma262Regex, table_preserves_unavailable_as_a_third_result) {
  const js::CompiledEcma262RegexTable table(
      std::vector<std::string_view>{"^(?=a)a$", "^[a-z]+$"});
  EXPECT_EQ(table.match_result("^(?=a)a$", "a"), js::PatternMatchResult::unavailable);
  EXPECT_EQ(table.match_result("^[a-z]+$", "abc"), js::PatternMatchResult::matched);
  EXPECT_EQ(table.match_result("^[a-z]+$", "123"), js::PatternMatchResult::not_matched);

  const auto fallback = js::make_std_regex_matcher();
  EXPECT_EQ(table.match_result_with("^(?=a)a$", "a", fallback), js::PatternMatchResult::matched);
  EXPECT_EQ(table.match_result_with("^(?=a)a$", "b", fallback), js::PatternMatchResult::not_matched);
}

TEST(OascppEcma262Regex, nonprecompiled_options_leave_unsupported_patterns_incomplete) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "string"},
      {"pattern", "^(?=a)a$"},
  }));
  const auto options = js::make_ecma_262_validation_options();
  const auto doc = make_document(Json("a"));
  const auto res = schema.validate(doc.root(), options);

  EXPECT_FALSE(res.complete());
  EXPECT_EQ(res.status(), ValidationStatus::incomplete);
  EXPECT_TRUE(res.errors().empty());
}

TEST(OascppEcma262Regex, evaluator_takes_precedence_over_legacy_matcher) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "string"},
      {"pattern", "^a$"},
  }));
  const auto doc = make_document(Json("a"));

  js::ValidationOptions options;
  bool matcher_called = false;
  bool evaluator_called = false;
  js::PatternMatchResult evaluation = js::PatternMatchResult::unavailable;
  options.pattern_matcher = [&](std::string_view, std::string_view) {
    matcher_called = true;
    return true;
  };
  options.pattern_evaluator = [&](std::string_view, std::string_view) {
    evaluator_called = true;
    return evaluation;
  };

  const auto unavailable = schema.validate(doc.root(), options);
  EXPECT_TRUE(evaluator_called);
  EXPECT_FALSE(matcher_called);
  EXPECT_FALSE(unavailable.complete());
  EXPECT_EQ(unavailable.status(), ValidationStatus::incomplete);
  EXPECT_TRUE(unavailable.errors().empty());

  evaluator_called = false;
  evaluation = js::PatternMatchResult::not_matched;
  const auto not_matched = schema.validate(doc.root(), options);
  EXPECT_TRUE(evaluator_called);
  EXPECT_FALSE(matcher_called);
  EXPECT_TRUE(not_matched.complete());
  EXPECT_EQ(not_matched.status(), ValidationStatus::invalid);
  EXPECT_EQ(not_matched.first_error_code(), js::SchemaError::string_pattern);
}

TEST(OascppEcma262Regex, unavailable_pattern_does_not_stop_other_pattern_properties) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"patternProperties",
       Json::object({
           {"^(?=x)x+$", Json::object({{"type", "integer"}})},
           {"^x", Json::object({{"type", "string"}})},
       })},
      {"additionalProperties", false},
  }));
  const auto options = js::make_ecma_262_validation_options(schema.compiled());

  const auto valid_doc = make_document(Json::object({{"xname", "1"}}));
  const auto valid = schema.validate(valid_doc.root(), options);
  EXPECT_FALSE(valid.complete());
  EXPECT_EQ(valid.status(), ValidationStatus::incomplete);
  EXPECT_TRUE(valid.errors().empty());

  const auto invalid_doc = make_document(Json::object({{"xname", 1}}));
  const auto invalid = schema.validate(invalid_doc.root(), options);
  EXPECT_FALSE(invalid.complete());
  EXPECT_EQ(invalid.status(), ValidationStatus::invalid);
  EXPECT_EQ(invalid.first_error_code(), js::SchemaError::type_mismatch);
}

TEST(OascppEcma262Regex, unavailable_pattern_properties_do_not_guess_unevaluated_coverage) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"patternProperties", Json::object({{"^(?=x)x+$", Json::object({})}})},
      {"unevaluatedProperties", false},
  }));
  const auto options = js::make_ecma_262_validation_options(schema.compiled());
  const auto doc = make_document(Json::object({{"xname", 1}}));
  const auto res = schema.validate(doc.root(), options);

  EXPECT_FALSE(res.complete());
  EXPECT_EQ(res.status(), ValidationStatus::incomplete);
  EXPECT_TRUE(res.errors().empty());
}

TEST(OascppEcma262Regex, fallback_resolves_pattern_properties_completely) {
  const js::Schema schema = compile_or_fail(Json::object({
      {"type", "object"},
      {"patternProperties", Json::object({{"^(?=x)x+$", Json::object({{"type", "integer"}})}})},
      {"additionalProperties", false},
  }));
  const js::PatternMatcher fallback = [](std::string_view pattern, std::string_view candidate) {
    return pattern == "^(?=x)x+$" && !candidate.empty() && candidate.front() == 'x';
  };
  const auto options = js::make_ecma_262_validation_options(schema.compiled(), fallback);

  const auto valid_doc = make_document(Json::object({{"xname", 1}}));
  const auto valid = schema.validate(valid_doc.root(), options);
  EXPECT_TRUE(valid.complete());
  EXPECT_EQ(valid.status(), ValidationStatus::valid);

  const auto invalid_doc = make_document(Json::object({{"xname", "wrong"}}));
  const auto invalid = schema.validate(invalid_doc.root(), options);
  EXPECT_TRUE(invalid.complete());
  EXPECT_EQ(invalid.status(), ValidationStatus::invalid);
  EXPECT_EQ(invalid.first_error_code(), js::SchemaError::type_mismatch);
}

TEST(OascppEcma262Regex, fallback_is_called_only_for_unsupported_patterns) {
  const js::CompiledEcma262RegexTable table;
  int fallback_calls = 0;
  const js::PatternMatcher fallback = [&](std::string_view, std::string_view) {
    ++fallback_calls;
    return true;
  };

  EXPECT_EQ(table.match_result_with("^(?=a)a$", "a", fallback), js::PatternMatchResult::matched);
  EXPECT_EQ(fallback_calls, 1);
  EXPECT_EQ(table.match_result_with("[unclosed", "a", fallback), js::PatternMatchResult::unavailable);
  EXPECT_EQ(fallback_calls, 1);
}
