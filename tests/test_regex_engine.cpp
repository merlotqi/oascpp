#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <oascpp/regex/detail/compiled_table.hpp>
#include <oascpp/regex/detail/compiler.hpp>
#include <oascpp/regex/detail/matcher.hpp>
#include <oascpp/regex/detail/program.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace oascpp::regex::detail;

[[nodiscard]] RegexCompileResult compile(std::string_view pattern) { return compile_regex(pattern); }

[[nodiscard]] bool matches(std::string_view pattern, std::string_view candidate) {
  const RegexCompileResult compiled = compile(pattern);
  EXPECT_EQ(compiled.status, RegexCompileStatus::ok) << "pattern: " << pattern << " reason: " << compiled.reason;
  return regex_search(compiled.program, candidate);
}

[[nodiscard]] bool matches_code_points(std::string_view pattern, std::initializer_list<std::uint32_t> points) {
  std::string candidate;
  for (const std::uint32_t point : points) {
    if (point < 0x80u) {
      candidate.push_back(static_cast<char>(point));
    } else if (point < 0x800u) {
      candidate.push_back(static_cast<char>(0xC0u | (point >> 6)));
      candidate.push_back(static_cast<char>(0x80u | (point & 0x3Fu)));
    } else if (point < 0x10000u) {
      candidate.push_back(static_cast<char>(0xE0u | (point >> 12)));
      candidate.push_back(static_cast<char>(0x80u | ((point >> 6) & 0x3Fu)));
      candidate.push_back(static_cast<char>(0x80u | (point & 0x3Fu)));
    } else {
      candidate.push_back(static_cast<char>(0xF0u | (point >> 18)));
      candidate.push_back(static_cast<char>(0x80u | ((point >> 12) & 0x3Fu)));
      candidate.push_back(static_cast<char>(0x80u | ((point >> 6) & 0x3Fu)));
      candidate.push_back(static_cast<char>(0x80u | (point & 0x3Fu)));
    }
  }
  return matches(pattern, candidate);
}

}  // namespace

TEST(OascppRegexEngine, compiles_common_patterns) {
  for (const std::string_view pattern :
       {"", "abc", "^abc$", "a+", "[a-z]+", "\\d{2,4}", "(a|bc)+", "^\\p{L}+$", "\\bword\\b", "[^\\s]+"}) {
    const RegexCompileResult compiled = compile(pattern);
    EXPECT_EQ(compiled.status, RegexCompileStatus::ok) << "pattern: " << pattern;
    EXPECT_TRUE(compiled.program.valid) << "pattern: " << pattern;
    EXPECT_FALSE(compiled.program.code.empty()) << "pattern: " << pattern;
  }
  EXPECT_TRUE(compile("^abc$").program.start_anchored);
  EXPECT_FALSE(compile("abc").program.start_anchored);
  EXPECT_EQ(compile("a{3}").program.min_length, 3u);
  EXPECT_EQ(compile("a{2,4}b").program.min_length, 3u);
  EXPECT_EQ(compile("(ab|c)*").program.min_length, 0u);
}

TEST(OascppRegexEngine, rejects_malformed_patterns) {
  for (const std::string_view pattern : {"[unclosed",
                                         "a{2,1}",
                                         "(a",
                                         "a**",
                                         "\\",
                                         "[z-a]",
                                         "*",
                                         ")",
                                         "(?i)a",
                                         "[b-a]",
                                         "a{3,2}",
                                         "\\p{NoSuchProperty}",
                                         "^*",
                                         "$+",
                                         "\\b?",
                                         "\\B*",
                                         "{1}",
                                         "{1,}",
                                         "{1,2}",
                                         "(?<>a)",
                                         "(?<1>a)",
                                         "(?<bad-name>a)",
                                         "(?<bad name>a)",
                                         "(?<bad.name>a)",
                                         "(?<unterminated",
                                         "\\a",
                                         "\\q",
                                         "[\\q]"}) {
    const RegexCompileResult compiled = compile(pattern);
    EXPECT_EQ(compiled.status, RegexCompileStatus::invalid) << "pattern: " << pattern;
    EXPECT_FALSE(compiled.program.valid) << "pattern: " << pattern;
    EXPECT_NE(compiled.reason, nullptr) << "pattern: " << pattern;
  }
}

TEST(OascppRegexEngine, assertions_may_be_quantified_only_through_groups) {
  EXPECT_TRUE(matches("(?:^)*", "anything"));
  EXPECT_TRUE(matches("(?:$)+", "anything"));
  EXPECT_TRUE(matches("^{", "{"));
  EXPECT_TRUE(matches("^{a}", "{a}"));
  EXPECT_TRUE(matches("(?<name>a)", "a"));
  EXPECT_TRUE(matches("(?<_a1$>a)", "a"));
  EXPECT_TRUE(matches("a{,2}", "a{,2}"));
  EXPECT_TRUE(matches("a{2", "a{2"));
  EXPECT_TRUE(matches("{a}", "{a}"));
}

TEST(OascppRegexEngine, identity_escapes_follow_unicode_mode) {
  EXPECT_TRUE(matches("^\\.$", "."));
  EXPECT_TRUE(matches("^\\+$", "+"));
  EXPECT_TRUE(matches("^[\\-]$", "-"));
  EXPECT_TRUE(matches("^[\\b]$", "\x08"));
  EXPECT_FALSE(compile("\\a").status == RegexCompileStatus::ok);
  EXPECT_FALSE(compile("[\\q]").status == RegexCompileStatus::ok);
}

TEST(OascppRegexEngine, flags_constructs_the_nfa_cannot_express) {
  for (const std::string_view pattern :
       {"(?=a)b", "(?!a)b", "(?<=a)b", "(?<!a)b", "(a)\\1", "\\k<name>", "\\p{Script=Greek}", "\\u{1F600}", "\\uD83D",
        "\\uDE00", "\\uD83D\\u1234", "(?<é>a)", "(?<\\u0061>a)"}) {
    const RegexCompileResult compiled = compile(pattern);
    EXPECT_EQ(compiled.status, RegexCompileStatus::unsupported) << "pattern: " << pattern;
    EXPECT_FALSE(compiled.program.valid) << "pattern: " << pattern;
  }
}

TEST(OascppRegexEngine, anchors_and_search_semantics) {
  EXPECT_TRUE(matches("^abc$", "abc"));
  EXPECT_FALSE(matches("^abc$", "xabc"));
  EXPECT_FALSE(matches("^abc$", "abcx"));
  EXPECT_TRUE(matches("abc", "xxabcxx"));
  EXPECT_FALSE(matches("^abc", "xabc"));
  EXPECT_TRUE(matches("abc$", "xxabc"));
  EXPECT_FALSE(matches("abc$", "abcx"));
  EXPECT_TRUE(matches("^$", ""));
  EXPECT_FALSE(matches("^$", "a"));
  EXPECT_TRUE(matches("", "anything"));
  // Without the multiline flag a line feed is not a match point for $ or ^.
  EXPECT_FALSE(matches("^a$", "a\n"));
  EXPECT_FALSE(matches("^a$", "\na"));
}

TEST(OascppRegexEngine, character_classes_and_shorthands) {
  EXPECT_TRUE(matches("^\\d+$", "0123456789"));
  EXPECT_FALSE(matches("^\\d+$", "12a"));
  EXPECT_TRUE(matches("^\\w+$", "azAZ09_"));
  EXPECT_FALSE(matches("^\\w+$", "a-b"));
  EXPECT_TRUE(matches("^\\s$", " "));
  EXPECT_TRUE(matches("^\\s$", "\t"));
  EXPECT_FALSE(matches("^\\s$", "x"));
  EXPECT_TRUE(matches("^[a-c]+$", "abcabc"));
  EXPECT_FALSE(matches("^[a-c]+$", "abd"));
  EXPECT_TRUE(matches("^[^0-9]+$", "abc"));
  EXPECT_FALSE(matches("^[^0-9]+$", "ab1"));
  EXPECT_TRUE(matches("^[\\w-]+$", "a-b_c"));
  EXPECT_TRUE(matches("^[\\]]$", "]"));
  EXPECT_TRUE(matches("^[.]$", "."));
  EXPECT_FALSE(matches("^[.]$", "a"));
  EXPECT_TRUE(matches("^[\\d\\s]+$", "1 2"));
}

TEST(OascppRegexEngine, quantifiers_and_alternation) {
  EXPECT_TRUE(matches("^a*$", ""));
  EXPECT_TRUE(matches("^a*$", "aaaa"));
  EXPECT_FALSE(matches("^a*$", "aaab"));
  EXPECT_TRUE(matches("^a+$", "a"));
  EXPECT_FALSE(matches("^a+$", ""));
  EXPECT_TRUE(matches("^ab?c$", "ac"));
  EXPECT_TRUE(matches("^ab?c$", "abc"));
  EXPECT_FALSE(matches("^ab?c$", "abbc"));
  EXPECT_TRUE(matches("^a{2,3}$", "aa"));
  EXPECT_TRUE(matches("^a{2,3}$", "aaa"));
  EXPECT_FALSE(matches("^a{2,3}$", "a"));
  EXPECT_FALSE(matches("^a{2,3}$", "aaaa"));
  EXPECT_TRUE(matches("^a{2,}$", "aaaaa"));
  EXPECT_FALSE(matches("^a{2,}$", "a"));
  EXPECT_TRUE(matches("^a{0}b$", "b"));
  EXPECT_TRUE(matches("^(a|bc)+$", "abcbcbca"));
  EXPECT_FALSE(matches("^(a|bc)+$", "abcbcbx"));
  // A brace that does not open a quantifier is a literal, as in ECMA-262 Annex B.
  EXPECT_TRUE(matches("^a{$", "a{"));
  EXPECT_TRUE(matches("^(?:ab)+$", "abab"));
  EXPECT_TRUE(matches("^(a|aa)+$", "aaaaaa"));
  EXPECT_TRUE(matches("^a+?b$", "aaab"));
}

TEST(OascppRegexEngine, supports_alternations_with_more_than_two_branches) {
  EXPECT_TRUE(matches("^(foo|bar|baz)$", "foo"));
  EXPECT_TRUE(matches("^(foo|bar|baz)$", "bar"));
  EXPECT_TRUE(matches("^(foo|bar|baz)$", "baz"));
  EXPECT_FALSE(matches("^(foo|bar|baz)$", "qux"));
  EXPECT_TRUE(matches("^(a|b|c){2}$", "ca"));
  EXPECT_FALSE(matches("^(a|b|c){2}$", "cd"));
}

TEST(OascppRegexEngine, word_boundaries) {
  EXPECT_TRUE(matches("\\bfoo\\b", "a foo b"));
  EXPECT_FALSE(matches("\\bfoo\\b", "afoob"));
  EXPECT_TRUE(matches("\\Bfoo\\B", "afoob c"));
  EXPECT_FALSE(matches("\\Bfoo\\B", "a foo b"));
  EXPECT_TRUE(matches("^\\babc\\b$", "abc"));
}

TEST(OascppRegexEngine, dot_counts_code_points_not_bytes) {
  EXPECT_TRUE(matches("^.$", "\xC3\xA9"));            // U+00E9
  EXPECT_FALSE(matches("^..$", "\xC3\xA9"));          // one code point, two bytes
  EXPECT_TRUE(matches("^.$", "\xF0\x9F\x98\x80"));    // U+1F600
  EXPECT_FALSE(matches("^..$", "\xF0\x9F\x98\x80"));  // one code point, four bytes
  EXPECT_FALSE(matches("^.$", "\n"));
  EXPECT_FALSE(matches("^.$", "\r"));
  EXPECT_FALSE(matches_code_points("^.$", {0x2028}));  // LINE SEPARATOR is a line terminator
  EXPECT_FALSE(matches_code_points("^.$", {0x2029}));  // PARAGRAPH SEPARATOR too
  EXPECT_TRUE(matches_code_points("^.$", {0x00A0}));
  EXPECT_TRUE(matches_code_points("^..$", {0x1F600, 0x00E9}));
}

TEST(OascppRegexEngine, unicode_properties) {
  EXPECT_TRUE(matches_code_points("^\\p{L}+$", {0x03B1, 0x03B2}));
  EXPECT_FALSE(matches_code_points("^\\p{L}+$", {0x0031}));
  EXPECT_TRUE(matches("^\\p{Lu}+$", "ABC"));
  EXPECT_FALSE(matches("^\\p{Lu}+$", "abc"));
  EXPECT_TRUE(matches("^\\p{Ll}+$", "abc"));
  EXPECT_FALSE(matches("^\\p{Ll}+$", "ABC"));
  EXPECT_TRUE(matches_code_points("^\\p{Nd}+$", {0x0663}));  // ARABIC-INDIC DIGIT THREE
  EXPECT_TRUE(matches("^\\p{Nd}+$", "42"));
  EXPECT_TRUE(matches("^\\P{L}$", "1"));
  EXPECT_FALSE(matches("^\\P{L}$", "a"));
  EXPECT_TRUE(matches("^\\p{ASCII}+$", "abc"));
  EXPECT_FALSE(matches("^\\p{ASCII}+$", "\xC3\xA9"));
  EXPECT_TRUE(matches("^\\P{ASCII}+$", "\xC3\xA9"));
  EXPECT_TRUE(matches_code_points("^\\p{Alphabetic}+$", {0x03B1}));
  EXPECT_FALSE(matches_code_points("^\\p{Alphabetic}+$", {0x0031}));
  EXPECT_TRUE(matches("^\\p{Letter}+$", "\xC3\xA9"));
  EXPECT_TRUE(matches("^\\p{Number}+$", "42"));
}

TEST(OascppRegexEngine, malformed_utf8_does_not_crash_or_match_wildly) {
  EXPECT_TRUE(matches("^.*$", "\xA9"));
  EXPECT_TRUE(matches("^.*$", "\xED\xA0\x80"));
  EXPECT_TRUE(matches("^.*$", "\xF0\x9F"));
  EXPECT_FALSE(matches("^a$", "\xA9"));
}

TEST(OascppRegexEngine, rejects_overlong_utf8_encodings) {
  EXPECT_FALSE(matches("^\\0$", "\xC0\x80"));
  EXPECT_TRUE(matches("^\\uFFFD$", "\xC0\x80"));
  EXPECT_FALSE(matches("^\\u0001$", "\xE0\x80\x81"));
  EXPECT_TRUE(matches("^\\uFFFD$", "\xE0\x80\x81"));
  EXPECT_TRUE(matches("^\\uFFFD$", "\xF0\x80\x80\x81"));
  EXPECT_TRUE(matches("^\\uFFFD$", "\xED\xA0\x80"));
  EXPECT_TRUE(matches("^\\uFFFD$", "\xF4\x90\x80\x80"));
  EXPECT_TRUE(matches("^.$", "\xF4\x8F\xBF\xBF"));
}

TEST(OascppRegexEngine, combines_surrogate_pair_escapes) {
  EXPECT_TRUE(matches("^\\uD83D\\uDE00$", "\xF0\x9F\x98\x80"));
  EXPECT_TRUE(matches("^[\\uD83D\\uDE00]$", "\xF0\x9F\x98\x80"));
  EXPECT_TRUE(matches("^\\uD83D\\uDE00+$", "\xF0\x9F\x98\x80\xF0\x9F\x98\x80"));
  EXPECT_EQ(compile("\\uD83D").status, RegexCompileStatus::unsupported);
  EXPECT_EQ(compile("\\uDE00").status, RegexCompileStatus::unsupported);
}

TEST(OascppRegexEngine, rejects_oversized_programs) {
  const RegexCompileResult compiled = compile("(a{100}){100}");
  EXPECT_NE(compiled.status, RegexCompileStatus::ok);
  EXPECT_FALSE(compiled.program.valid);
  EXPECT_LE(compiled.program.code.size(), max_regex_instructions);
}

TEST(OascppRegexEngine, enforces_compiler_resource_budgets) {
  const RegexCompileResult too_long = compile(std::string(max_regex_pattern_bytes + 1, 'a'));
  EXPECT_EQ(too_long.status, RegexCompileStatus::unsupported);

  const RegexCompileResult too_many_nodes = compile(std::string(max_regex_nodes + 1, 'a'));
  EXPECT_EQ(too_many_nodes.status, RegexCompileStatus::unsupported);

  std::string nested(max_regex_depth + 1, '(');
  nested.push_back('a');
  nested.append(max_regex_depth + 1, ')');
  const RegexCompileResult too_deep = compile(nested);
  EXPECT_EQ(too_deep.status, RegexCompileStatus::unsupported);

  const std::string many_ranges = "[" + std::string(max_regex_class_ranges + 1, 'a') + "]";
  const RegexCompileResult too_many_ranges = compile(many_ranges);
  EXPECT_EQ(too_many_ranges.status, RegexCompileStatus::unsupported);
}

TEST(OascppRegexEngine, accepts_patterns_at_resource_budget_boundaries) {
  const std::size_t longest_name = max_regex_pattern_bytes - 6;
  const std::string largest_pattern = "(?<" + std::string(longest_name, 'a') + ">a)";
  ASSERT_EQ(largest_pattern.size(), max_regex_pattern_bytes);
  const RegexCompileResult largest = compile(largest_pattern);
  EXPECT_EQ(largest.status, RegexCompileStatus::ok) << largest.reason;

  std::string nested(max_regex_depth, '(');
  nested.push_back('a');
  nested.append(max_regex_depth, ')');
  const RegexCompileResult deepest = compile(nested);
  EXPECT_EQ(deepest.status, RegexCompileStatus::ok) << deepest.reason;

  const std::string largest_class = "[" + std::string(max_regex_class_ranges, 'a') + "]";
  const RegexCompileResult largest_ranges = compile(largest_class);
  EXPECT_EQ(largest_ranges.status, RegexCompileStatus::ok) << largest_ranges.reason;
}

TEST(OascppRegexEngine, nested_empty_repeats_do_not_expand_quadratically) {
  const auto start = std::chrono::steady_clock::now();
  const RegexCompileResult compiled = compile("((?:){65535}){65535}");
  const auto elapsed = std::chrono::steady_clock::now() - start;
  ASSERT_EQ(compiled.status, RegexCompileStatus::ok) << compiled.reason;
  EXPECT_LE(compiled.program.code.size(), max_regex_instructions);
  EXPECT_TRUE(regex_search(compiled.program, ""));
  EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 250);
}

TEST(OascppRegexEngine, pathological_patterns_stay_sub_millisecond_per_kilobyte) {
  const std::string failing(64u * 1024u, 'a');
  std::string with_tail = failing;
  with_tail.push_back('!');
#if defined(OASCPP_TESTS_SANITIZERS_ENABLED)
  // Sanitizer instrumentation and unoptimized builds carry a large constant
  // factor. Keep a bounded upper limit without treating that overhead as a
  // regex performance regression; benchmarks measure the optimized build.
  constexpr std::int64_t time_limit_ms = 5000;
#else
  constexpr std::int64_t time_limit_ms = 250;
#endif
  // ([a-zA-Z]+)*$ is absent here on purpose: being nullable it legitimately matches the
  // empty string at the end of any text, which is what ECMA-262 specifies.
  for (const std::string_view pattern : {"(a+)+$", "(a|aa)+$", "a+$", "^(a*)*$", "^(a|aa)*$"}) {
    const RegexCompileResult compiled = compile(pattern);
    ASSERT_EQ(compiled.status, RegexCompileStatus::ok) << "pattern: " << pattern;
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(regex_search(compiled.program, with_tail)) << "pattern: " << pattern;
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    EXPECT_LT(milliseconds, time_limit_ms) << "pattern: " << pattern << " took " << milliseconds << " ms";
  }
  EXPECT_TRUE(matches("(a|aa)+$", failing));
  EXPECT_TRUE(matches("([a-zA-Z]+)*$", with_tail));
}

TEST(OascppRegexEngine, table_dedupes_and_finds_patterns) {
  CompiledTable table;
  EXPECT_TRUE(table.empty());
  const RegexId first = table.add("^a+$");
  const RegexId second = table.add("^b+$");
  const RegexId duplicate = table.add("^a+$");
  EXPECT_EQ(table.size(), 2u);
  EXPECT_EQ(first, duplicate);
  EXPECT_NE(first, second);
  EXPECT_EQ(table.find("^a+$"), first);
  EXPECT_EQ(table.find("^c$"), invalid_regex_id);
  EXPECT_TRUE(table.matches(first, "aaa"));
  EXPECT_FALSE(table.matches(first, "bbb"));
  EXPECT_TRUE(table.matches(second, "bbb"));
  EXPECT_TRUE(table.matches("^b+$", "bbb"));
  EXPECT_FALSE(table.matches("^unknown$", "anything"));
  EXPECT_EQ(table.status(first), RegexCompileStatus::ok);
  ASSERT_NE(table.program(first), nullptr);
  EXPECT_TRUE(table.program(first)->start_anchored);
}

TEST(OascppRegexEngine, table_records_compile_failures) {
  CompiledTable table({"^[a-z]+$", "[unclosed", "(?=a)b"});
  EXPECT_EQ(table.size(), 3u);
  const RegexId invalid = table.find("[unclosed");
  ASSERT_NE(invalid, invalid_regex_id);
  EXPECT_EQ(table.status(invalid), RegexCompileStatus::invalid);
  EXPECT_EQ(table.program(invalid), nullptr);
  EXPECT_FALSE(table.matches(invalid, "anything"));
  const RegexId unsupported = table.find("(?=a)b");
  ASSERT_NE(unsupported, invalid_regex_id);
  EXPECT_EQ(table.status(unsupported), RegexCompileStatus::unsupported);
  EXPECT_EQ(table.program(unsupported), nullptr);
  const RegexId usable = table.find("^[a-z]+$");
  ASSERT_NE(usable, invalid_regex_id);
  EXPECT_TRUE(table.matches(usable, "abc"));
  EXPECT_FALSE(table.matches(usable, "ABC"));
}

TEST(OascppRegexEngine, matcher_facade_matches_regex_search) {
  const RegexCompileResult compiled = compile("^[0-9]{3}$");
  ASSERT_EQ(compiled.status, RegexCompileStatus::ok);
  const RegexMatcher matcher;
  EXPECT_TRUE(matcher.matches(compiled.program, "123"));
  EXPECT_FALSE(matcher.matches(compiled.program, "1234"));
  EXPECT_TRUE(regex_search(compiled.program, "123"));
}

TEST(OascppRegexEngine, bounded_repeat_keeps_optional_continuations) {
  // {m,n} compiles to m copies plus n-m optionals. Each optional's continuation slots used
  // to be dropped when the previous fragment fell through, so a tail shorter than the
  // maximum never matched.
  EXPECT_TRUE(matches("x{0,2}y", "y"));
  EXPECT_TRUE(matches("x{0,2}y", "xy"));
  EXPECT_TRUE(matches("x{0,2}y", "xxy"));
  // Unanchored, "xxxy" still contains "xy", so only the anchored form rejects it.
  EXPECT_TRUE(matches("x{0,2}y", "xxxy"));
  EXPECT_TRUE(matches("^x{0,2}y$", "xxy"));
  EXPECT_FALSE(matches("^x{0,2}y$", "xxxy"));
  EXPECT_TRUE(matches("^[a-c]{2,4}$", "ab"));
  EXPECT_TRUE(matches("^[a-c]{2,4}$", "abca"));
  EXPECT_FALSE(matches("^[a-c]{2,4}$", "a"));
  EXPECT_FALSE(matches("^[a-c]{2,4}$", "abcab"));
  EXPECT_TRUE(matches("^\\+[1-9][0-9]{7,14}$", "+14155550199"));
  EXPECT_FALSE(matches("^\\+[1-9][0-9]{7,14}$", "+04155550199"));
  EXPECT_TRUE(matches("a{1,3}", "a"));
}
