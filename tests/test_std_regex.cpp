#include <gtest/gtest.h>

#include <oascpp/regex/match.hpp>
#include <oascpp/regex/std.hpp>
#include <string>
#include <string_view>
#include <vector>

// The std::regex engine is intentionally deprecated. These tests pin down its
// wrapper semantics (including known limitations) while it remains available as
// a fallback and differential-testing baseline, so suppress the deprecation
// diagnostics only within this translation unit.
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif

namespace {

namespace js = oascpp::regex;
using oascpp::regex::MatchResult;

}  // namespace

TEST(StdRegex, match_result_distinguishes_all_three_states) {
  const auto evaluate = js::make_std_evaluator();
  EXPECT_EQ(evaluate("^abc$", "abc"), MatchResult::matched);
  EXPECT_EQ(evaluate("^abc$", "xyz"), MatchResult::not_matched);
  EXPECT_EQ(evaluate("[unclosed", "anything"), MatchResult::unavailable);

  // The boolean Matcher necessarily collapses unavailable into false. This is
  // the interface gap the Evaluator exists to close.
  const auto matcher = js::make_std_matcher();
  EXPECT_FALSE(matcher("[unclosed", "anything"));
  EXPECT_FALSE(matcher("^abc$", "xyz"));
}

TEST(StdRegex, compiled_table_keeps_tri_state_and_dedupes) {
  const js::CompiledStdTable table({"^a+$", "^[a-z]+$", "^a+$"});
  EXPECT_EQ(table.size(), 2u);
  EXPECT_FALSE(table.empty());

  const auto evaluator = js::CompiledStdTable({"^a+$", "[unclosed"}).into_evaluator();
  EXPECT_EQ(evaluator("^a+$", "aaa"), MatchResult::matched);
  EXPECT_EQ(evaluator("^a+$", "bbb"), MatchResult::not_matched);
  // Invalid pattern: unavailable, not a silent non-match.
  EXPECT_EQ(evaluator("[unclosed", "aaa"), MatchResult::unavailable);
  // A pattern not in the table is compiled on demand instead of being reported
  // as a non-match, so one table can serve several schemas.
  EXPECT_EQ(evaluator("^zzz$", "zzz"), MatchResult::matched);
}

TEST(StdRegex, is_valid_reports_compile_success) {
  EXPECT_TRUE(js::is_valid_std_regex("^[a-z]+$"));
  EXPECT_TRUE(js::is_valid_std_regex("(a)\\1"));
  EXPECT_FALSE(js::is_valid_std_regex("[unclosed"));
  EXPECT_FALSE(js::is_valid_std_regex("a{2,1}"));
}

TEST(StdRegex, negated_property_is_unhandled) {
  // translate_unicode_classes() only rewrites \p{...}; \P{...} passes through
  // untouched and std::regex rejects it as an invalid identity escape.
  EXPECT_FALSE(js::is_valid_std_regex("\\P{L}"));
  EXPECT_EQ(js::make_std_evaluator()("\\P{L}", "x"), MatchResult::unavailable);

  // The positive form is translated into an ASCII-oriented class.
  EXPECT_TRUE(js::is_valid_std_regex("\\p{L}+"));
  EXPECT_EQ(js::make_std_evaluator()("\\p{L}+", "abc"), MatchResult::matched);
}

TEST(StdRegex, short_property_form_is_literal_not_a_property) {
  // ECMAScript only requires \p{...}; the brace-less \pL is an identity escape
  // followed by 'L' here. std::regex accepts it but it means the literal "pL",
  // not a letter property. This is a boundary, not a bug — document it so the
  // differential tests never assert ECMA-262 semantics for this spelling.
  EXPECT_TRUE(js::is_valid_std_regex("\\pL"));
  const auto evaluate = js::make_std_evaluator();
  EXPECT_EQ(evaluate("\\pL", "pL"), MatchResult::matched);
  EXPECT_EQ(evaluate("\\pL", "L"), MatchResult::not_matched);
}

TEST(StdRegex, translated_property_classes_are_ascii_shapes) {
  const auto evaluate = js::make_std_evaluator();
  EXPECT_EQ(evaluate("\\p{Nd}+", "123"), MatchResult::matched);
  EXPECT_EQ(evaluate("\\p{Nd}+", "abc"), MatchResult::not_matched);
  EXPECT_EQ(evaluate("\\p{Lu}+", "ABC"), MatchResult::matched);
  EXPECT_EQ(evaluate("\\p{Lu}+", "abc"), MatchResult::not_matched);
  // \p{P} maps to ASCII punctuation ranges only, not Unicode punctuation.
  EXPECT_EQ(evaluate("\\p{P}+", "!?"), MatchResult::matched);
  // \p{L} treats every non-ASCII byte as a letter (byte-oriented approximation).
  EXPECT_EQ(evaluate("\\p{L}+", "\xC3\xA9"), MatchResult::matched);
}

TEST(StdRegex, backreference_detection_is_conservative_inside_classes) {
  // The has_backref scan does not track character classes, so `[\1]` is treated
  // as if it contained a backreference and `nosubs` is not set. That only costs
  // a little performance; it cannot change the match result. Whichever way a
  // particular standard library classifies `[\1]`, the wrapper stays coherent:
  // validity, boolean matching and tri-state evaluation agree.
  constexpr std::string_view pattern = "[\\1]";
  const bool valid = js::is_valid_std_regex(pattern);
  const auto evaluator = js::make_std_evaluator();
  const auto matcher = js::make_std_matcher();
  const MatchResult result = evaluator(pattern, "\x01");
  EXPECT_EQ(result == MatchResult::unavailable, !valid);
  EXPECT_EQ(matcher(pattern, "\x01"), result == MatchResult::matched);
  EXPECT_EQ(js::CompiledStdTable({pattern}).match_result(pattern, "\x01"), result);

  // A genuine backreference still works when the library supports it.
  EXPECT_EQ(evaluator("(a)\\1", "aa"), MatchResult::matched);
  EXPECT_EQ(evaluator("(a)\\1", "ab"), MatchResult::not_matched);
}

TEST(StdRegex, per_call_and_table_paths_agree) {
  const std::vector<std::string_view> patterns = {"^abc$", "[unclosed", "\\p{L}+", "^\\d{2}$"};
  const auto per_call = js::make_std_evaluator();
  const auto evaluator = js::make_std_evaluator(patterns);
  const std::vector<std::string_view> candidates = {"abc", "xyz", "12", "", "\xC3\xA9"};
  for (const std::string_view pattern : patterns) {
    for (const std::string_view candidate : candidates) {
      EXPECT_EQ(evaluator(pattern, candidate), per_call(pattern, candidate))
          << "pattern=" << pattern << " candidate=" << candidate;
    }
  }
}

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
