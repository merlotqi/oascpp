#include <gtest/gtest.h>

#include <string_view>

#include "../src/schema/detail/uri.hpp"

namespace {

using oascpp::schema::detail::ParsedUri;
using oascpp::schema::detail::canonical_uri;
using oascpp::schema::detail::parse_uri;
using oascpp::schema::detail::percent_decode;
using oascpp::schema::detail::resolve_uri;

TEST(OascppUri, parses_full_uri) {
  const ParsedUri u = parse_uri("https://example.com:8080/a/b?q=1#frag");
  EXPECT_EQ(u.scheme, "https");
  EXPECT_TRUE(u.has_authority);
  EXPECT_EQ(u.authority, "example.com:8080");
  EXPECT_EQ(u.path, "/a/b");
  EXPECT_TRUE(u.has_query);
  EXPECT_EQ(u.query, "q=1");
  EXPECT_TRUE(u.has_fragment);
  EXPECT_EQ(u.fragment, "frag");
}

TEST(OascppUri, resolves_relative_references_per_rfc3986) {
  const std::string_view base = "http://a/b/c/d;p?q";
  EXPECT_EQ(resolve_uri(base, "g"), "http://a/b/c/g");
  EXPECT_EQ(resolve_uri(base, "./g"), "http://a/b/c/g");
  EXPECT_EQ(resolve_uri(base, "/g"), "http://a/g");
  EXPECT_EQ(resolve_uri(base, "//g"), "http://g");
  EXPECT_EQ(resolve_uri(base, "?y"), "http://a/b/c/d;p?y");
  EXPECT_EQ(resolve_uri(base, "#s"), "http://a/b/c/d;p?q#s");
  EXPECT_EQ(resolve_uri(base, "../g"), "http://a/b/g");
  EXPECT_EQ(resolve_uri(base, "../../g"), "http://a/g");
  EXPECT_EQ(resolve_uri(base, "../../../g"), "http://a/g");
  EXPECT_EQ(resolve_uri(base, ""), "http://a/b/c/d;p?q");
}

TEST(OascppUri, strips_fragment_for_canonical_uri) {
  EXPECT_EQ(canonical_uri("https://example.com/root.json#"), "https://example.com/root.json");
  EXPECT_EQ(canonical_uri("https://example.com/root.json#/$defs/foo"), "https://example.com/root.json");
}

TEST(OascppUri, percent_decodes_json_pointer_tokens) {
  EXPECT_EQ(percent_decode("hello%20world%25%2F"), "hello world%/");
  EXPECT_EQ(percent_decode("%7E0"), "~0");
}

}  // namespace
