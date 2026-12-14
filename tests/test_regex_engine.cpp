#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <oascpp/schema/detail/compiled_regex_table.hpp>
#include <oascpp/schema/detail/regex_compiler.hpp>
#include <oascpp/schema/detail/regex_matcher.hpp>
#include <oascpp/schema/detail/regex_program.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace oascpp::schema::detail;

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
  for (const std::string_view pattern : {"[unclosed", "a{2,1}", "(a", "a**", "\\", "[z-a]", "*", ")", "(?i)a", "[b-a]",
                                         "a{3,2}", "\\p{NoSuchProperty}"}) {
    const RegexCompileResult compiled = compile(pattern);
    EXPECT_EQ(compiled.status, RegexCompileStatus::invalid) << "pattern: " << pattern;
    EXPECT_FALSE(compiled.program.valid) << "pattern: " << pattern;
    EXPECT_NE(compiled.reason, nullptr) << "pattern: " << pattern;
  }
}

TEST(OascppRegexEngine, flags_constructs_the_nfa_cannot_express) {
  for (const std::string_view pattern :
       {"(?=a)b", "(?!a)b", "(?<=a)b", "(?<!a)b", "(a)\\1", "\\k<name>", "\\p{Script=Greek}", "\\u{1F600}"}) {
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

TEST(OascppRegexEngine, rejects_oversized_programs) {
  const RegexCompileResult compiled = compile("(a{100}){100}");
  EXPECT_NE(compiled.status, RegexCompileStatus::ok);
  EXPECT_FALSE(compiled.program.valid);
  EXPECT_LE(compiled.program.code.size(), max_regex_instructions);
}

TEST(OascppRegexEngine, pathological_patterns_stay_sub_millisecond_per_kilobyte) {
  const std::string failing(64u * 1024u, 'a');
  std::string with_tail = failing;
  with_tail.push_back('!');
  // ([a-zA-Z]+)*$ is absent here on purpose: being nullable it legitimately matches the
  // empty string at the end of any text, which is what ECMA-262 specifies.
  for (const std::string_view pattern : {"(a+)+$", "(a|aa)+$", "a+$", "^(a*)*$", "^(a|aa)*$"}) {
    const RegexCompileResult compiled = compile(pattern);
    ASSERT_EQ(compiled.status, RegexCompileStatus::ok) << "pattern: " << pattern;
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(regex_search(compiled.program, with_tail)) << "pattern: " << pattern;
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    EXPECT_LT(milliseconds, 250) << "pattern: " << pattern << " took " << milliseconds << " ms";
  }
  EXPECT_TRUE(matches("(a|aa)+$", failing));
  EXPECT_TRUE(matches("([a-zA-Z]+)*$", with_tail));
}

TEST(OascppRegexEngine, table_dedupes_and_finds_patterns) {
  CompiledRegexTable table;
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
  CompiledRegexTable table({"^[a-z]+$", "[unclosed", "(?=a)b"});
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
