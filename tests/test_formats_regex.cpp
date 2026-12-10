#include <gtest/gtest.h>

#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/std_regex.hpp>

namespace {

namespace js = oascpp::schema;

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

}  // namespace
