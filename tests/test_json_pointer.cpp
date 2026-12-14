#include <gtest/gtest.h>

#include <oascpp/json_pointer.hpp>
#include <string>

#include "json_dsl.hpp"

namespace {

using oascpp_test::Json;
using oascpp_test::make_document;

}  // namespace

TEST(Oascpp, pointer_escapes_reserved_characters) {
  EXPECT_EQ(oascpp::escape_pointer_token("a~b/c"), std::string("a~0b~1c"));
  EXPECT_EQ(oascpp::escape_pointer_token("plain"), std::string("plain"));
  EXPECT_EQ(oascpp::escape_pointer_token(""), std::string());
}

TEST(Oascpp, pointer_unescapes_reserved_characters) {
  EXPECT_EQ(oascpp::unescape_pointer_token("a~0b~1c"), std::string("a~b/c"));
  EXPECT_EQ(oascpp::unescape_pointer_token("~2"), std::string("~2"));
  EXPECT_EQ(oascpp::unescape_pointer_token("trailing~"), std::string("trailing~"));
}

TEST(Oascpp, pointer_round_trips) {
  const std::string token = "a/b~c//~~";
  EXPECT_EQ(oascpp::unescape_pointer_token(oascpp::escape_pointer_token(token)), token);
}

TEST(OascppJsonPointer, strict_parse_rejects_malformed_pointers_and_escapes) {
  const auto missing_slash = oascpp::parse_json_pointer("alpha/beta");
  ASSERT_FALSE(missing_slash.has_value());
  EXPECT_EQ(missing_slash.error().code, oascpp::CoreError::parse_error);

  const auto unknown_escape = oascpp::parse_json_pointer("/a~2b");
  ASSERT_FALSE(unknown_escape.has_value());
  EXPECT_EQ(unknown_escape.error().code, oascpp::CoreError::parse_error);

  const auto truncated_escape = oascpp::parse_json_pointer("/trailing~");
  ASSERT_FALSE(truncated_escape.has_value());
  EXPECT_EQ(truncated_escape.error().code, oascpp::CoreError::parse_error);
}

TEST(OascppJsonPointer, strict_parse_and_resolution_follow_rfc6901) {
  const auto document = make_document(Json::object({
      {"a/b", Json::object({{"~key", Json::array({Json(10), Json(20)})}})},
      {"", Json("empty-token")},
  }));

  const auto pointer = oascpp::parse_json_pointer("/a~1b/~0key/1");
  ASSERT_TRUE(pointer.has_value());
  const auto resolved = oascpp::resolve_json_pointer(document.root(), pointer.value());
  ASSERT_TRUE(resolved.valid());
  ASSERT_TRUE(resolved.is_integer());
  EXPECT_EQ(resolved.as_integer(), 20);

  const auto empty_token = oascpp::parse_json_pointer("/");
  ASSERT_TRUE(empty_token.has_value());
  EXPECT_EQ(oascpp::resolve_json_pointer(document.root(), empty_token.value()).as_string(), "empty-token");

  const auto root_pointer = oascpp::parse_json_pointer("");
  ASSERT_TRUE(root_pointer.has_value());
  EXPECT_EQ(oascpp::resolve_json_pointer(document.root(), root_pointer.value()), document.root());
}

TEST(OascppJsonPointer, array_indices_must_be_canonical) {
  const auto document = make_document(Json::array({Json(10), Json(20)}));

  const auto canonical = oascpp::parse_json_pointer("/1");
  ASSERT_TRUE(canonical.has_value());
  EXPECT_EQ(oascpp::resolve_json_pointer(document.root(), canonical.value()).as_integer(), 20);

  const auto leading_zero = oascpp::parse_json_pointer("/01");
  ASSERT_TRUE(leading_zero.has_value());
  EXPECT_FALSE(oascpp::resolve_json_pointer(document.root(), leading_zero.value()).valid());

  const auto non_numeric = oascpp::parse_json_pointer("/x");
  ASSERT_TRUE(non_numeric.has_value());
  EXPECT_FALSE(oascpp::resolve_json_pointer(document.root(), non_numeric.value()).valid());
}
