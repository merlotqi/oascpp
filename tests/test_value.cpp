#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <oascpp/document_builder.hpp>
#include <oascpp/value.hpp>
#include <stdexcept>
#include <string>
#include <string_view>

#include "json_dsl.hpp"

namespace {

using oascpp::DocumentBuilder;
using oascpp::ParsedDocument;
using oascpp::ValueType;
using oascpp::ValueView;

// Children of "tags" are created between the root members on purpose: child
// indices must not depend on nodes being laid out in document order.
ParsedDocument make_sample_document() {
  DocumentBuilder builder;

  const DocumentBuilder::NodeId root = builder.make_object();

  const DocumentBuilder::NodeId name = builder.make_string("oascpp");
  builder.append_member(root, "name", name);

  const DocumentBuilder::NodeId count = builder.make_integer(std::int64_t{3});
  builder.append_member(root, "count", count);

  const DocumentBuilder::NodeId tags = builder.make_array();
  const DocumentBuilder::NodeId first = builder.make_string("a");
  const DocumentBuilder::NodeId second = builder.make_string("b");
  builder.append(tags, first);
  builder.append(tags, second);
  builder.append_member(root, "tags", tags);

  const DocumentBuilder::NodeId ratio = builder.make_real(0.5);
  builder.append_member(root, "ratio", ratio);

  const DocumentBuilder::NodeId enabled = builder.make_boolean(true);
  builder.append_member(root, "enabled", enabled);

  const DocumentBuilder::NodeId nothing = builder.make_null();
  builder.append_member(root, "nothing", nothing);

  return builder.finish();
}

}  // namespace

TEST(Oascpp, value_root_exposes_the_first_node) {
  const ParsedDocument document = make_sample_document();
  const ValueView root = document.root();

  EXPECT_TRUE(root.valid());
  EXPECT_TRUE(root.is_object());
  EXPECT_TRUE(root.type() == ValueType::object);
  EXPECT_EQ(root.size(), std::size_t{6});
  EXPECT_TRUE(!root.empty());
  EXPECT_EQ(document.node_count(), std::size_t{9});
}

TEST(Oascpp, value_reads_scalars) {
  const ParsedDocument document = make_sample_document();
  const ValueView root = document.root();

  EXPECT_EQ(root.find("name").as_string(), std::string_view("oascpp"));
  EXPECT_EQ(root.find("count").as_integer(), std::int64_t{3});
  EXPECT_TRUE(root.find("ratio").as_double() == 0.5);
  EXPECT_TRUE(root.find("enabled").as_boolean());
  EXPECT_TRUE(root.find("nothing").is_null());
  EXPECT_TRUE(root.contains("name"));
  EXPECT_TRUE(!root.contains("absent"));
  EXPECT_TRUE(!root.find("absent").valid());
}

TEST(Oascpp, value_iterates_members_in_append_order) {
  const ParsedDocument document = make_sample_document();
  const ValueView root = document.root();

  std::string keys;
  std::size_t members = 0;
  for (const ValueView member : root) {
    keys.append(member.key());
    keys.push_back(',');
    ++members;
  }

  EXPECT_EQ(members, std::size_t{6});
  EXPECT_EQ(keys, std::string("name,count,tags,ratio,enabled,nothing,"));
}

TEST(Oascpp, value_reads_array_elements) {
  const ParsedDocument document = make_sample_document();
  const ValueView tags = document.root().find("tags");

  EXPECT_TRUE(tags.is_array());
  EXPECT_EQ(tags.size(), std::size_t{2});
  EXPECT_EQ(tags.at(0).as_string(), std::string_view("a"));
  EXPECT_EQ(tags.at(1).as_string(), std::string_view("b"));
  EXPECT_TRUE(!tags.at(2).valid());

  std::string joined;
  for (const ValueView element : tags) {
    joined.append(element.as_string());
  }
  EXPECT_EQ(joined, std::string("ab"));
}

TEST(Oascpp, value_invalid_views_are_safe) {
  const ValueView missing;

  EXPECT_TRUE(!missing.valid());
  EXPECT_TRUE(missing.type() == ValueType::null_value);
  EXPECT_EQ(missing.size(), std::size_t{0});
  EXPECT_EQ(missing.as_string(), std::string_view());
  EXPECT_TRUE(!missing.find("x").valid());
  EXPECT_TRUE(missing.begin() == missing.end());

  const ParsedDocument document = make_sample_document();
  const ValueView name = document.root().find("name");
  EXPECT_TRUE(!name.at(0).valid());
  EXPECT_EQ(name.size(), std::size_t{0});
}

TEST(Oascpp, value_empty_document_has_no_root) {
  const ParsedDocument document;

  EXPECT_TRUE(document.empty());
  EXPECT_EQ(document.node_count(), std::size_t{0});
  EXPECT_TRUE(!document.root().valid());
}

TEST(Oascpp, value_keeps_number_precision) {
  DocumentBuilder builder;
  const DocumentBuilder::NodeId array = builder.make_array();

  const DocumentBuilder::NodeId negative = builder.make_integer(std::int64_t{-7});
  builder.append(array, negative);

  const DocumentBuilder::NodeId wide = builder.make_unsigned(std::uint64_t{18446744073709551615ULL});
  builder.append(array, wide);

  const ParsedDocument document = builder.finish();
  const ValueView root = document.root();

  const oascpp::NumberView signed_number = root.at(0).as_number();
  EXPECT_TRUE(signed_number.is_integer);
  EXPECT_TRUE(!signed_number.is_unsigned);
  EXPECT_EQ(signed_number.as_signed, std::int64_t{-7});

  const oascpp::NumberView wide_number = root.at(1).as_number();
  EXPECT_TRUE(wide_number.is_integer);
  EXPECT_TRUE(wide_number.is_unsigned);
  EXPECT_EQ(wide_number.as_unsigned, std::uint64_t{18446744073709551615ULL});
  EXPECT_EQ(wide_number.as_signed, std::int64_t{0});
}

TEST(Oascpp, value_stores_empty_keys_and_strings) {
  DocumentBuilder builder;
  const DocumentBuilder::NodeId root = builder.make_object();
  const DocumentBuilder::NodeId empty = builder.make_string("");
  builder.append_member(root, "", empty);

  const ParsedDocument document = builder.finish();
  const ValueView member = document.root().find("");

  EXPECT_TRUE(member.valid());
  EXPECT_EQ(member.as_string(), std::string_view());
  EXPECT_EQ(member.key(), std::string_view());
  EXPECT_EQ(document.root().size(), std::size_t{1});
}

TEST(Oascpp, value_compares_by_identity) {
  const ParsedDocument document = make_sample_document();
  const ValueView root = document.root();

  EXPECT_TRUE(root == document.root());
  EXPECT_TRUE(root != root.find("name"));
  EXPECT_TRUE(ValueView() == ValueView());
}

TEST(Oascpp, value_compares_large_numbers_without_rounding_integers) {
  const ParsedDocument integer = make_document(oascpp_test::Json(9007199254740993LL));
  const ParsedDocument rounded_real = make_document(oascpp_test::Json(9007199254740992.0));

  EXPECT_TRUE(!oascpp::deep_equal(integer.root(), rounded_real.root()));
}

TEST(Oascpp, document_builder_rejects_reused_nodes_and_cycles) {
  DocumentBuilder builder;
  const auto root = builder.make_array();
  const auto object = builder.make_object();
  const auto nested = builder.make_array();

  bool wrong_parent_rejected = false;
  try {
    builder.append_member(root, "bad", object);
  } catch (const std::invalid_argument&) {
    wrong_parent_rejected = true;
  }
  EXPECT_TRUE(wrong_parent_rejected);

  builder.append(root, object);
  bool reused_node_rejected = false;
  try {
    builder.append(root, object);
  } catch (const std::logic_error&) {
    reused_node_rejected = true;
  }
  EXPECT_TRUE(reused_node_rejected);

  builder.append_member(object, "nested", nested);
  bool cycle_rejected = false;
  try {
    builder.append(nested, root);
  } catch (const std::logic_error&) {
    cycle_rejected = true;
  }
  EXPECT_TRUE(cycle_rejected);
}

TEST(Oascpp, deep_equal_handles_very_deep_nesting_without_stack_overflow) {
  auto make_deep_array = [](std::size_t depth, std::int64_t leaf_value) {
    DocumentBuilder builder;
    auto current = builder.make_array();
    for (std::size_t i = 0; i < depth; ++i) {
      const auto next = builder.make_array();
      builder.append(current, next);
      current = next;
    }
    builder.append(current, builder.make_integer(leaf_value));
    return builder.finish();
  };

  constexpr std::size_t kDepth = 20000;
  const ParsedDocument a = make_deep_array(kDepth, 42);
  const ParsedDocument b = make_deep_array(kDepth, 42);
  const ParsedDocument c = make_deep_array(kDepth, 99);

  EXPECT_TRUE(oascpp::deep_equal(a.root(), b.root()));
  EXPECT_FALSE(oascpp::deep_equal(a.root(), c.root()));
}

// Objects above the indexing threshold keep a sorted child-id slice instead of
// being scanned. These tests pin the behaviour the index must preserve:
// document-order iteration, first-occurrence lookup for duplicate keys, and
// name-based (not positional) equality.
ParsedDocument make_wide_object(std::size_t member_count) {
  DocumentBuilder builder;
  const auto root = builder.make_object();
  for (std::size_t index = 0; index < member_count; ++index) {
    builder.append_member(root, "key_" + std::to_string(index), builder.make_integer(static_cast<std::int64_t>(index)));
  }
  return builder.finish();
}

TEST(Oascpp, value_finds_members_of_indexed_objects) {
  constexpr std::size_t kMembers = 64;
  const ParsedDocument document = make_wide_object(kMembers);
  const ValueView root = document.root();

  for (std::size_t index = 0; index < kMembers; ++index) {
    const std::string name = "key_" + std::to_string(index);
    const ValueView member = root.find(name);
    ASSERT_TRUE(member.valid()) << name;
    EXPECT_EQ(member.as_integer(), static_cast<std::int64_t>(index));
    EXPECT_TRUE(root.contains(name));
  }

  EXPECT_FALSE(root.find("key_missing").valid());
  EXPECT_FALSE(root.contains("key_missing"));
  // The lower_bound must not accept a prefix of an existing key.
  EXPECT_FALSE(root.find("key_1x").valid());
}

TEST(Oascpp, value_index_preserves_iteration_order) {
  const ParsedDocument document = make_wide_object(32);
  std::int64_t expected = 0;
  for (const ValueView member : document.root()) {
    EXPECT_EQ(member.as_integer(), expected);
    ++expected;
  }
  EXPECT_EQ(expected, 32);
}

TEST(Oascpp, value_index_resolves_duplicate_keys_to_the_first_occurrence) {
  DocumentBuilder builder;
  const auto root = builder.make_object();
  for (int index = 0; index < 12; ++index) {
    builder.append_member(root, "dup", builder.make_integer(index));
  }
  builder.append_member(root, "zzz", builder.make_integer(-1));
  const ParsedDocument document = builder.finish();

  const ValueView found = document.root().find("dup");
  ASSERT_TRUE(found.valid());
  EXPECT_EQ(found.as_integer(), 0);
}

TEST(Oascpp, deep_equal_matches_large_objects_by_name_not_position) {
  constexpr int kMembers = 40;
  DocumentBuilder a_builder;
  const auto a_root = a_builder.make_object();
  for (int index = 0; index < kMembers; ++index) {
    a_builder.append_member(a_root, "k" + std::to_string(index), a_builder.make_integer(index));
  }
  DocumentBuilder b_builder;
  const auto b_root = b_builder.make_object();
  for (int index = kMembers - 1; index >= 0; --index) {
    b_builder.append_member(b_root, "k" + std::to_string(index), b_builder.make_integer(index));
  }
  DocumentBuilder c_builder;
  const auto c_root = c_builder.make_object();
  for (int index = 0; index < kMembers; ++index) {
    c_builder.append_member(c_root, "k" + std::to_string(index), c_builder.make_integer(index == 7 ? -7 : index));
  }

  const ParsedDocument a = a_builder.finish();
  const ParsedDocument b = b_builder.finish();
  const ParsedDocument c = c_builder.finish();

  EXPECT_TRUE(oascpp::deep_equal(a.root(), b.root()));
  EXPECT_FALSE(oascpp::deep_equal(a.root(), c.root()));
}

TEST(Oascpp, document_builder_try_append_returns_errors_without_throwing) {
  DocumentBuilder builder;
  const auto arr = builder.make_array();
  const auto obj = builder.make_object();
  const auto nested = builder.make_array();

  EXPECT_FALSE(builder.try_append_member(arr, "bad", obj).has_value());
  EXPECT_EQ(builder.try_append_member(arr, "bad", obj).error().code, oascpp::CoreError::invalid_type);
  EXPECT_FALSE(builder.try_append(arr, 9999).has_value());
  EXPECT_EQ(builder.try_append(arr, 9999).error().code, oascpp::CoreError::invalid_value);

  ASSERT_TRUE(builder.try_append(arr, obj).has_value());
  EXPECT_FALSE(builder.try_append(arr, obj).has_value());
  EXPECT_EQ(builder.try_append(arr, obj).error().code, oascpp::CoreError::circular_reference);

  ASSERT_TRUE(builder.try_append_member(obj, "nested", nested).has_value());
  EXPECT_FALSE(builder.try_append(nested, arr).has_value());
  EXPECT_EQ(builder.try_append(nested, arr).error().code, oascpp::CoreError::circular_reference);

  const ParsedDocument doc = builder.finish();
  EXPECT_TRUE(doc.root().is_array());
  EXPECT_TRUE(doc.root().at(0).find("nested").is_array());
}
