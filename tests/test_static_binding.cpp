#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <oascpp/binding.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/compiler.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "json_dsl.hpp"

using oascpp_test::Json;
using oascpp_test::make_document;

namespace static_binding_test {

struct Address {
  std::int32_t postcode = 0;
};

struct User {
  std::string name;
  Address home;
  std::vector<Address> addresses;
  std::vector<std::vector<int>> scores;
  std::optional<Address> office;
  std::vector<bool> flags;
};

struct MapHolder {
  std::map<std::string, int> counts;
  std::unordered_map<std::string, std::string> labels;
};

enum class PetStatus {
  available,
  pending,
  sold,
};

struct Pet {
  std::string name;
  PetStatus status = PetStatus::available;
};

struct CustomTag {
  std::string prefix;
  std::string value;
};

struct TaggedItem {
  CustomTag primary;
  std::optional<CustomTag> secondary;
};

using SystemClock = std::chrono::system_clock;

struct StandardTypesHolder {
  std::filesystem::path config_path;
  std::chrono::milliseconds timeout{0};
  std::chrono::duration<double> scale{0.0};
  SystemClock::time_point created_at;
  std::optional<std::filesystem::path> fallback_path;
  std::vector<std::chrono::seconds> intervals;
};

struct StandardErrorHolder {
  std::filesystem::path config_path;
  std::chrono::milliseconds timeout{0};
  SystemClock::time_point when;
};

struct Cat {
  std::string name;
  int lives = 0;
};

struct Dog {
  std::string name;
  bool good_boy = false;
};

struct GenericPet {
  std::string name;
};

using PetVariant = std::variant<Cat, Dog>;
using PetWithFallback = std::variant<Cat, Dog, GenericPet>;

struct OneOfAlpha {
  std::string alpha;
};

struct OneOfBeta {
  int beta = 0;
};

struct OneOfAmbiguousA {
  std::string shared;
};

struct OneOfAmbiguousB {
  std::string shared;
};

struct NestedRetryConfig {
  int retries = 0;
};

struct ConfigDefaults {
  std::string host;
  int port = 0;
  NestedRetryConfig nested;
};

struct OptionalDefaultConfig {
  std::optional<int> timeout;
};

struct ContainerDefaultsConfig {
  std::vector<NestedRetryConfig> items;
  std::map<std::string, NestedRetryConfig> by_name;
};

struct ApiItem {
  std::optional<int> id;
  std::string name;
  std::string tier;
  std::optional<std::string> secret;
};

struct StreamLogItem {
  std::optional<int> id;
  std::string message;
  std::string level;
};

struct StreamEventItem {
  int seq = 0;
  std::string type;
  std::optional<std::string> internal_token;
};

struct UnifiedAlpha {
  std::string label;
  int count = 0;
};

struct UnifiedBeta {
  bool flag = false;
};

using UnifiedVariant = std::variant<UnifiedAlpha, UnifiedBeta>;

}  // namespace static_binding_test

OASCPP_STATIC_BIND(static_binding_test::Address,
                   oascpp::static_field("postal-code", &static_binding_test::Address::postcode));

OASCPP_STATIC_BIND(static_binding_test::User, oascpp::static_field("name", &static_binding_test::User::name),
                   oascpp::static_field("home", &static_binding_test::User::home),
                   oascpp::static_field("addresses", &static_binding_test::User::addresses),
                   oascpp::static_field("scores", &static_binding_test::User::scores),
                   oascpp::static_field("office", &static_binding_test::User::office),
                   oascpp::static_field("flags", &static_binding_test::User::flags));

OASCPP_STATIC_BIND(static_binding_test::MapHolder,
                   oascpp::static_field("counts", &static_binding_test::MapHolder::counts),
                   oascpp::static_field("labels", &static_binding_test::MapHolder::labels));

OASCPP_STATIC_ENUM(static_binding_test::PetStatus,
                   oascpp::enum_entry("available", static_binding_test::PetStatus::available),
                   oascpp::enum_entry("pending", static_binding_test::PetStatus::pending),
                   oascpp::enum_entry("sold", static_binding_test::PetStatus::sold));

OASCPP_STATIC_BIND(static_binding_test::Pet, oascpp::static_field("name", &static_binding_test::Pet::name),
                   oascpp::static_field("status", &static_binding_test::Pet::status));

template <>
struct oascpp::BindingTraits<static_binding_test::CustomTag> {
  static oascpp::Result<static_binding_test::CustomTag> decode(oascpp::ValueView input) {
    if (!input.is_string()) {
      return oascpp::Error{oascpp::schema::SchemaError::type_mismatch, "expected prefix:value string"};
    }
    const std::string_view text = input.as_string();
    const std::size_t colon = text.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 == text.size()) {
      return oascpp::Error{oascpp::CoreError::invalid_value, "expected non-empty prefix and value separated by ':'"};
    }
    return static_binding_test::CustomTag{std::string(text.substr(0, colon)), std::string(text.substr(colon + 1))};
  }
};

OASCPP_STATIC_BIND(static_binding_test::TaggedItem,
                   oascpp::static_field("primary", &static_binding_test::TaggedItem::primary),
                   oascpp::static_field("secondary", &static_binding_test::TaggedItem::secondary));

OASCPP_STATIC_BIND(static_binding_test::StandardTypesHolder,
                   oascpp::static_field("config_path", &static_binding_test::StandardTypesHolder::config_path),
                   oascpp::static_field("timeout_ms", &static_binding_test::StandardTypesHolder::timeout),
                   oascpp::static_field("scale", &static_binding_test::StandardTypesHolder::scale),
                   oascpp::static_field("created_at", &static_binding_test::StandardTypesHolder::created_at),
                   oascpp::static_field("fallback_path", &static_binding_test::StandardTypesHolder::fallback_path),
                   oascpp::static_field("intervals", &static_binding_test::StandardTypesHolder::intervals));

OASCPP_STATIC_BIND(static_binding_test::StandardErrorHolder,
                   oascpp::static_field("path", &static_binding_test::StandardErrorHolder::config_path),
                   oascpp::static_field("timeout", &static_binding_test::StandardErrorHolder::timeout),
                   oascpp::static_field("when", &static_binding_test::StandardErrorHolder::when));

OASCPP_STATIC_BIND(static_binding_test::Cat, oascpp::static_field("name", &static_binding_test::Cat::name),
                   oascpp::static_field("lives", &static_binding_test::Cat::lives));

OASCPP_STATIC_BIND(static_binding_test::Dog, oascpp::static_field("name", &static_binding_test::Dog::name),
                   oascpp::static_field("good_boy", &static_binding_test::Dog::good_boy));

OASCPP_STATIC_BIND(static_binding_test::GenericPet,
                   oascpp::static_field("name", &static_binding_test::GenericPet::name));

OASCPP_STATIC_VARIANT(static_binding_test::PetVariant, "kind",
                      oascpp::static_variant_case<static_binding_test::Cat>("cat"),
                      oascpp::static_variant_case<static_binding_test::Dog>("dog"));

OASCPP_STATIC_VARIANT(static_binding_test::PetWithFallback, "kind",
                      oascpp::static_variant_case<static_binding_test::Cat>("cat"),
                      oascpp::static_variant_case<static_binding_test::Dog>("dog"),
                      oascpp::variant_default<static_binding_test::GenericPet>());

OASCPP_STATIC_BIND(static_binding_test::OneOfAlpha,
                   oascpp::static_field("alpha", &static_binding_test::OneOfAlpha::alpha));

OASCPP_STATIC_BIND(static_binding_test::OneOfBeta, oascpp::static_field("beta", &static_binding_test::OneOfBeta::beta));

OASCPP_STATIC_BIND(static_binding_test::OneOfAmbiguousA,
                   oascpp::static_field("shared", &static_binding_test::OneOfAmbiguousA::shared));

OASCPP_STATIC_BIND(static_binding_test::OneOfAmbiguousB,
                   oascpp::static_field("shared", &static_binding_test::OneOfAmbiguousB::shared));

OASCPP_STATIC_BIND(static_binding_test::NestedRetryConfig,
                   oascpp::static_field("retries", &static_binding_test::NestedRetryConfig::retries));

OASCPP_STATIC_BIND(static_binding_test::ConfigDefaults,
                   oascpp::static_field("host", &static_binding_test::ConfigDefaults::host),
                   oascpp::static_field("port", &static_binding_test::ConfigDefaults::port),
                   oascpp::static_field("nested", &static_binding_test::ConfigDefaults::nested));

OASCPP_STATIC_BIND(static_binding_test::OptionalDefaultConfig,
                   oascpp::static_field("timeout", &static_binding_test::OptionalDefaultConfig::timeout));

OASCPP_STATIC_BIND(static_binding_test::ContainerDefaultsConfig,
                   oascpp::static_field("items", &static_binding_test::ContainerDefaultsConfig::items),
                   oascpp::static_field("by_name", &static_binding_test::ContainerDefaultsConfig::by_name));

OASCPP_STATIC_BIND(static_binding_test::ApiItem, oascpp::static_field("id", &static_binding_test::ApiItem::id),
                   oascpp::static_field("name", &static_binding_test::ApiItem::name),
                   oascpp::static_field("tier", &static_binding_test::ApiItem::tier),
                   oascpp::static_field("secret", &static_binding_test::ApiItem::secret));

OASCPP_STATIC_BIND(static_binding_test::StreamLogItem,
                   oascpp::static_field("id", &static_binding_test::StreamLogItem::id),
                   oascpp::static_field("message", &static_binding_test::StreamLogItem::message),
                   oascpp::static_field("level", &static_binding_test::StreamLogItem::level));

OASCPP_STATIC_BIND(static_binding_test::StreamEventItem,
                   oascpp::static_field("seq", &static_binding_test::StreamEventItem::seq),
                   oascpp::static_field("type", &static_binding_test::StreamEventItem::type),
                   oascpp::static_field("internal_token", &static_binding_test::StreamEventItem::internal_token));

OASCPP_STATIC_BIND(static_binding_test::UnifiedAlpha, oascpp::field("label", &static_binding_test::UnifiedAlpha::label),
                   oascpp::field("count", &static_binding_test::UnifiedAlpha::count));

OASCPP_STATIC_BIND(static_binding_test::UnifiedBeta, oascpp::field("flag", &static_binding_test::UnifiedBeta::flag));

OASCPP_STATIC_VARIANT(static_binding_test::UnifiedVariant, "type",
                      oascpp::variant_case<static_binding_test::UnifiedAlpha>("alpha"),
                      oascpp::variant_case<static_binding_test::UnifiedBeta>("beta"));

namespace {

using namespace static_binding_test;

TEST(StaticBinding, decodes_nested_structs_vectors_and_optionals) {
  const Json home = Json::object({{"postal-code", 10001}});
  const Json other = Json::object({{"postal-code", 10002}});
  const auto doc = make_document(Json::object({
      {"name", "Alice"},
      {"home", home},
      {"addresses", Json::array({home, other})},
      {"scores", Json::array({Json::array({1, 2}), Json::array({3})})},
      {"flags", Json::array({true, false})},
  }));

  const auto result = oascpp::decode<User>(doc.root());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value().name, "Alice");
  EXPECT_EQ(result.value().home.postcode, 10001);
  ASSERT_EQ(result.value().addresses.size(), 2u);
  EXPECT_EQ(result.value().addresses[1].postcode, 10002);
  EXPECT_EQ(result.value().scores[0][1], 2);
  EXPECT_FALSE(result.value().office.has_value());
  ASSERT_EQ(result.value().flags.size(), 2u);
  EXPECT_TRUE(result.value().flags[0]);
  EXPECT_FALSE(result.value().flags[1]);
}

TEST(StaticBinding, reports_nested_json_pointer_error_paths) {
  const auto doc = make_document(Json::object({
      {"name", "Alice"},
      {"home", Json::object({})},
      {"addresses",
       Json::array({Json::object({{"postal-code", 10001}}), Json::object({{"postal-code", 2147483648LL}})})},
      {"scores", Json::array({Json::array({true})})},
      {"office", nullptr},
      {"flags", Json::array({})},
  }));

  const auto result = oascpp::decode<User>(doc.root());
  ASSERT_FALSE(result.has_value());
  const auto& errors = result.diagnostics().errors();
  ASSERT_EQ(errors.size(), 3u);
  EXPECT_EQ(errors[0].instance_path.to_string(), "/home/postal-code");
  EXPECT_EQ(errors[0].code, oascpp::CoreError::missing_field);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/addresses/1/postal-code");
  EXPECT_EQ(errors[1].code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[2].instance_path.to_string(), "/scores/0/0");
  EXPECT_EQ(errors[2].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(StaticBinding, decodes_maps_and_reports_map_key_paths) {
  const auto doc = make_document(Json::object({
      {"counts", Json::object({{"apples", 3}, {"oranges", 7}})},
      {"labels", Json::object({{"env", "prod"}, {"region", "us-east"}})},
  }));

  const auto result = oascpp::decode<MapHolder>(doc.root());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value().counts.at("apples"), 3);
  EXPECT_EQ(result.value().counts.at("oranges"), 7);
  EXPECT_EQ(result.value().labels.at("env"), "prod");
  EXPECT_EQ(result.value().labels.at("region"), "us-east");

  const auto bad_doc = make_document(Json::object({
      {"counts", Json::object({{"ok", 1}, {"bad", "not-an-int"}})},
      {"labels", Json::object({})},
  }));
  const auto bad = oascpp::decode<MapHolder>(bad_doc.root());
  ASSERT_FALSE(bad.has_value());
  ASSERT_EQ(bad.diagnostics().errors().size(), 1u);
  EXPECT_EQ(bad.diagnostics().errors()[0].instance_path.to_string(), "/counts/bad");
  EXPECT_EQ(bad.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(StaticBinding, decodes_enums_and_rejects_invalid_values) {
  const auto doc = make_document(Json::object({{"name", "Rex"}, {"status", "pending"}}));
  const auto ok = oascpp::decode<Pet>(doc.root());
  ASSERT_TRUE(ok.has_value());
  EXPECT_EQ(ok.value().name, "Rex");
  EXPECT_EQ(ok.value().status, PetStatus::pending);

  const auto unknown_doc = make_document(Json::object({{"name", "Rex"}, {"status", "adopted"}}));
  const auto unknown = oascpp::decode<Pet>(unknown_doc.root());
  ASSERT_FALSE(unknown.has_value());
  ASSERT_EQ(unknown.diagnostics().errors().size(), 1u);
  EXPECT_EQ(unknown.diagnostics().errors()[0].instance_path.to_string(), "/status");
  EXPECT_EQ(unknown.diagnostics().errors()[0].code, oascpp::schema::SchemaError::enum_mismatch);

  const auto wrong_type_doc = make_document(Json::object({{"name", "Rex"}, {"status", 42}}));
  const auto wrong_type = oascpp::decode<Pet>(wrong_type_doc.root());
  ASSERT_FALSE(wrong_type.has_value());
  ASSERT_EQ(wrong_type.diagnostics().errors().size(), 1u);
  EXPECT_EQ(wrong_type.diagnostics().errors()[0].instance_path.to_string(), "/status");
  EXPECT_EQ(wrong_type.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(StaticBinding, decodes_custom_traits_and_optional_custom) {
  const auto doc = make_document(Json::object({{"primary", "env:prod"}, {"secondary", "tier:gold"}}));
  const auto ok = oascpp::decode<TaggedItem>(doc.root());
  ASSERT_TRUE(ok.has_value());
  EXPECT_EQ(ok.value().primary.prefix, "env");
  EXPECT_EQ(ok.value().primary.value, "prod");
  ASSERT_TRUE(ok.value().secondary.has_value());
  EXPECT_EQ(ok.value().secondary->prefix, "tier");
  EXPECT_EQ(ok.value().secondary->value, "gold");

  const auto bad_doc = make_document(Json::object({{"primary", "missing-colon"}}));
  const auto bad = oascpp::decode<TaggedItem>(bad_doc.root());
  ASSERT_FALSE(bad.has_value());
  ASSERT_EQ(bad.diagnostics().errors().size(), 1u);
  EXPECT_EQ(bad.diagnostics().errors()[0].instance_path.to_string(), "/primary");
  EXPECT_EQ(bad.diagnostics().errors()[0].code, oascpp::CoreError::invalid_value);
}

TEST(StaticBinding, decodes_discriminated_variant_without_default) {
  const auto cat_doc = make_document(Json::object({{"kind", "cat"}, {"name", "Whiskers"}, {"lives", 9}}));
  const auto cat_res = oascpp::decode<PetVariant>(cat_doc.root());
  ASSERT_TRUE(cat_res.has_value());
  ASSERT_TRUE(std::holds_alternative<Cat>(cat_res.value()));
  EXPECT_EQ(std::get<Cat>(cat_res.value()).name, "Whiskers");
  EXPECT_EQ(std::get<Cat>(cat_res.value()).lives, 9);

  const auto dog_doc = make_document(Json::object({{"kind", "dog"}, {"name", "Fido"}, {"good_boy", true}}));
  const auto dog_res = oascpp::decode<PetVariant>(dog_doc.root());
  ASSERT_TRUE(dog_res.has_value());
  ASSERT_TRUE(std::holds_alternative<Dog>(dog_res.value()));
  EXPECT_EQ(std::get<Dog>(dog_res.value()).name, "Fido");
  EXPECT_TRUE(std::get<Dog>(dog_res.value()).good_boy);

  const auto missing_disc = make_document(Json::object({{"name", "Mystery"}}));
  const auto missing_res = oascpp::decode<PetVariant>(missing_disc.root());
  ASSERT_FALSE(missing_res.has_value());
  EXPECT_EQ(missing_res.diagnostics().errors()[0].instance_path.to_string(), "/kind");
  EXPECT_EQ(missing_res.diagnostics().errors()[0].code, oascpp::CoreError::missing_field);

  const auto bad_disc = make_document(Json::object({{"kind", 123}, {"name", "Mystery"}}));
  const auto bad_disc_res = oascpp::decode<PetVariant>(bad_disc.root());
  ASSERT_FALSE(bad_disc_res.has_value());
  EXPECT_EQ(bad_disc_res.diagnostics().errors()[0].instance_path.to_string(), "/kind");
  EXPECT_EQ(bad_disc_res.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);

  const auto unknown_disc = make_document(Json::object({{"kind", "lizard"}, {"name", "Liz"}}));
  const auto unknown_res = oascpp::decode<PetVariant>(unknown_disc.root());
  ASSERT_FALSE(unknown_res.has_value());
  EXPECT_EQ(unknown_res.diagnostics().errors()[0].instance_path.to_string(), "/kind");
  EXPECT_EQ(unknown_res.diagnostics().errors()[0].code, oascpp::schema::SchemaError::enum_mismatch);
}

TEST(StaticBinding, decodes_discriminated_variant_with_default) {
  const auto cat_doc = make_document(Json::object({{"kind", "cat"}, {"name", "Mittens"}, {"lives", 7}}));
  const auto cat_res = oascpp::decode<PetWithFallback>(cat_doc.root());
  ASSERT_TRUE(cat_res.has_value());
  ASSERT_TRUE(std::holds_alternative<Cat>(cat_res.value()));
  EXPECT_EQ(std::get<Cat>(cat_res.value()).lives, 7);

  const auto missing_disc = make_document(Json::object({{"name", "UnknownPet"}}));
  const auto missing_res = oascpp::decode<PetWithFallback>(missing_disc.root());
  ASSERT_TRUE(missing_res.has_value());
  ASSERT_TRUE(std::holds_alternative<GenericPet>(missing_res.value()));
  EXPECT_EQ(std::get<GenericPet>(missing_res.value()).name, "UnknownPet");

  const auto unknown_disc = make_document(Json::object({{"kind", "hamster"}, {"name", "Nibbles"}}));
  const auto unknown_res = oascpp::decode<PetWithFallback>(unknown_disc.root());
  ASSERT_TRUE(unknown_res.has_value());
  ASSERT_TRUE(std::holds_alternative<GenericPet>(unknown_res.value()));
  EXPECT_EQ(std::get<GenericPet>(unknown_res.value()).name, "Nibbles");

  const auto bad_disc = make_document(Json::object({{"kind", false}, {"name", "Bad"}}));
  const auto bad_res = oascpp::decode<PetWithFallback>(bad_disc.root());
  ASSERT_FALSE(bad_res.has_value());
  EXPECT_EQ(bad_res.diagnostics().errors()[0].instance_path.to_string(), "/kind");
  EXPECT_EQ(bad_res.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(StaticBinding, decodes_generic_one_of_variant) {
  using DistinctVariant = std::variant<OneOfAlpha, OneOfBeta>;
  const auto alpha_doc = make_document(Json::object({{"alpha", "hello"}}));
  const auto alpha_res = oascpp::decode<DistinctVariant>(alpha_doc.root());
  ASSERT_TRUE(alpha_res.has_value());
  ASSERT_TRUE(std::holds_alternative<OneOfAlpha>(alpha_res.value()));
  EXPECT_EQ(std::get<OneOfAlpha>(alpha_res.value()).alpha, "hello");

  const auto beta_doc = make_document(Json::object({{"beta", 42}}));
  const auto beta_res = oascpp::decode<DistinctVariant>(beta_doc.root());
  ASSERT_TRUE(beta_res.has_value());
  ASSERT_TRUE(std::holds_alternative<OneOfBeta>(beta_res.value()));
  EXPECT_EQ(std::get<OneOfBeta>(beta_res.value()).beta, 42);

  const auto none_doc = make_document(Json::object({{"other", true}}));
  const auto none_res = oascpp::decode<DistinctVariant>(none_doc.root());
  ASSERT_FALSE(none_res.has_value());
  EXPECT_EQ(none_res.diagnostics().first_error_code(), oascpp::schema::SchemaError::composition_one_of);

  using AmbiguousVariant = std::variant<OneOfAmbiguousA, OneOfAmbiguousB>;
  const auto ambig_doc = make_document(Json::object({{"shared", "clash"}}));
  const auto ambig_res = oascpp::decode<AmbiguousVariant>(ambig_doc.root());
  ASSERT_FALSE(ambig_res.has_value());
  EXPECT_EQ(ambig_res.diagnostics().first_error_code(), oascpp::schema::SchemaError::composition_one_of);
}

TEST(StaticBinding, applies_schema_defaults_and_respects_apply_defaults_option) {
  const auto schema_doc = make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"host", Json::object({{"type", "string"}, {"default", "localhost"}})},
           {"port", Json::object({{"type", "integer"}, {"default", 8080}})},
           {"nested", Json::object({
                          {"type", "object"},
                          {"default", Json::object({})},
                          {"properties", Json::object({
                                             {"retries", Json::object({{"type", "integer"}, {"default", 3}})},
                                         })},
                      })},
       })},
  }));
  const auto compiled = oascpp::schema::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value());

  const auto empty_input = make_document(Json::object({}));
  const auto with_defaults =
      oascpp::decode<ConfigDefaults>(empty_input.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(with_defaults.has_value());
  EXPECT_EQ(with_defaults.value().host, "localhost");
  EXPECT_EQ(with_defaults.value().port, 8080);
  EXPECT_EQ(with_defaults.value().nested.retries, 3);

  const auto without_defaults = oascpp::decode<ConfigDefaults>(empty_input.root(), compiled.value(),
                                                               compiled.value().root(), oascpp::DecodeOptions{false});
  ASSERT_FALSE(without_defaults.has_value());
  ASSERT_EQ(without_defaults.diagnostics().errors().size(), 3u);
  EXPECT_EQ(without_defaults.diagnostics().errors()[0].instance_path.to_string(), "/host");
  EXPECT_EQ(without_defaults.diagnostics().errors()[0].code, oascpp::CoreError::missing_field);
  EXPECT_EQ(without_defaults.diagnostics().errors()[1].instance_path.to_string(), "/port");
  EXPECT_EQ(without_defaults.diagnostics().errors()[2].instance_path.to_string(), "/nested");
}

TEST(StaticBinding, schema_defaults_optional_null_and_containers) {
  const auto opt_schema_doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({{"timeout", Json::object({{"type", "integer"}, {"default", 30}})}})},
  }));
  const auto opt_compiled = oascpp::schema::compile_schema(opt_schema_doc);
  ASSERT_TRUE(opt_compiled.has_value());

  const auto missing_doc = make_document(Json::object({}));
  const auto missing_res =
      oascpp::decode<OptionalDefaultConfig>(missing_doc.root(), opt_compiled.value(), opt_compiled.value().root());
  ASSERT_TRUE(missing_res.has_value());
  ASSERT_TRUE(missing_res.value().timeout.has_value());
  EXPECT_EQ(*missing_res.value().timeout, 30);

  const auto null_doc = make_document(Json::object({{"timeout", nullptr}}));
  const auto null_res =
      oascpp::decode<OptionalDefaultConfig>(null_doc.root(), opt_compiled.value(), opt_compiled.value().root());
  ASSERT_TRUE(null_res.has_value());
  EXPECT_FALSE(null_res.value().timeout.has_value());

  const auto container_schema_doc = make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"items", Json::object({
                         {"type", "array"},
                         {"items", Json::object({
                                       {"type", "object"},
                                       {"properties", Json::object({{"retries", Json::object({{"type", "integer"},
                                                                                              {"default", 4}})}})},
                                   })},
                     })},
           {"by_name",
            Json::object({
                {"type", "object"},
                {"additionalProperties",
                 Json::object({
                     {"type", "object"},
                     {"properties", Json::object({{"retries", Json::object({{"type", "integer"}, {"default", 6}})}})},
                 })},
            })},
       })},
  }));
  const auto container_compiled = oascpp::schema::compile_schema(container_schema_doc);
  ASSERT_TRUE(container_compiled.has_value());

  const auto input_doc = make_document(Json::object({
      {"items", Json::array({Json::object({}), Json::object({{"retries", 9}})})},
      {"by_name", Json::object({{"alpha", Json::object({})}, {"beta", Json::object({{"retries", 2}})}})},
  }));
  const auto decoded = oascpp::decode<ContainerDefaultsConfig>(input_doc.root(), container_compiled.value(),
                                                               container_compiled.value().root());
  ASSERT_TRUE(decoded.has_value());
  ASSERT_EQ(decoded.value().items.size(), 2u);
  EXPECT_EQ(decoded.value().items[0].retries, 4);
  EXPECT_EQ(decoded.value().items[1].retries, 9);
  ASSERT_EQ(decoded.value().by_name.size(), 2u);
  EXPECT_EQ(decoded.value().by_name.at("alpha").retries, 6);
  EXPECT_EQ(decoded.value().by_name.at("beta").retries, 2);
}

TEST(StaticBinding, openapi_document_decodes_all_entry_points_without_bindings) {
  auto spec = make_document(Json::object({
      {"openapi", "3.2.0"},
      {"info", Json::object({{"title", "Static Binding E2E"}, {"version", "1.0.0"}})},
      {"components",
       Json::object({
           {"schemas",
            Json::object({
                {"Item", Json::object({
                             {"type", "object"},
                             {"properties", Json::object({
                                                {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                                                {"name", Json::object({{"type", "string"}, {"minLength", 1}})},
                                                {"tier", Json::object({{"type", "string"}, {"default", "standard"}})},
                                                {"secret", Json::object({{"type", "string"}, {"writeOnly", true}})},
                                            })},
                             {"required", Json::array({"name"})},
                         })},
            })},
       })},
      {"paths",
       Json::object({
           {"/items",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "createItem"},
                     {"requestBody",
                      Json::object({
                          {"required", true},
                          {"content", Json::object({
                                          {"application/json",
                                           Json::object({
                                               {"schema", Json::object({{"$ref", "#/components/schemas/Item"}})},
                                           })},
                                      })},
                      })},
                     {"responses",
                      Json::object({
                          {"201",
                           Json::object({
                               {"description", "Created"},
                               {"content", Json::object({
                                               {"application/json",
                                                Json::object({
                                                    {"schema", Json::object({{"$ref", "#/components/schemas/Item"}})},
                                                })},
                                           })},
                           })},
                      })},
                 })},
            })},
           {"/logs",
            Json::object({
                {"post",
                 Json::object({
                     {"operationId", "ingestLogs"},
                     {"requestBody",
                      Json::object({
                          {"required", true},
                          {"content",
                           Json::object({
                               {"application/jsonl",
                                Json::object({
                                    {"itemSchema",
                                     Json::object({
                                         {"type", "object"},
                                         {"properties",
                                          Json::object({
                                              {"id", Json::object({{"type", "integer"}, {"readOnly", true}})},
                                              {"message", Json::object({{"type", "string"}, {"minLength", 1}})},
                                              {"level", Json::object({{"type", "string"}, {"default", "info"}})},
                                          })},
                                         {"required", Json::array({"message"})},
                                     })},
                                })},
                           })},
                      })},
                     {"responses", Json::object({{"202", Json::object({{"description", "Accepted"}})}})},
                 })},
            })},
           {"/events",
            Json::object({
                {"get",
                 Json::object({
                     {"operationId", "streamEvents"},
                     {"responses",
                      Json::object({
                          {"200",
                           Json::object({
                               {"description", "Event stream"},
                               {"content", Json::object({
                                               {"text/event-stream",
                                                Json::object({
                                                    {"itemSchema",
                                                     Json::object({
                                                         {"type", "object"},
                                                         {"properties",
                                                          Json::object({
                                                              {"seq", Json::object({{"type", "integer"}})},
                                                              {"type", Json::object({{"type", "string"}})},
                                                              {"internal_token",
                                                               Json::object({{"type", "string"}, {"writeOnly", true}})},
                                                          })},
                                                         {"required", Json::array({"seq", "type"})},
                                                     })},
                                                })},
                                           })},
                           })},
                      })},
                 })},
            })},
       })},
  }));

  const auto compiled = oascpp::openapi::Document::compile(std::move(spec));
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const oascpp::openapi::Document& api = compiled.value();

  // 1. schema_target() -> decode<T> (with default fallback and missing schema error)
  const auto schema_input = make_document(Json::object({{"name", "Widget"}}));
  const auto item_target = api.schema_target("Item");
  ASSERT_TRUE(item_target.has_value());
  const auto schema_res = item_target->decode<ApiItem>(schema_input.root());
  ASSERT_TRUE(schema_res.has_value());
  EXPECT_FALSE(schema_res.value().id.has_value());
  EXPECT_EQ(schema_res.value().name, "Widget");
  EXPECT_EQ(schema_res.value().tier, "standard");
  EXPECT_FALSE(schema_res.value().secret.has_value());

  const auto missing_schema = api.schema_target("NoSuchSchema");
  ASSERT_FALSE(missing_schema.has_value());
  EXPECT_EQ(missing_schema.error().code, oascpp::schema::SchemaError::schema_invalid);

  // 2. operation()->request_body()->decode<T> (both lookups, default fallback, and readOnly rejection)
  const auto create_op_id = api.operation("createItem");
  ASSERT_TRUE(create_op_id.has_value());
  const auto create_req_id = create_op_id->request_body("application/json");
  ASSERT_TRUE(create_req_id.has_value());

  const auto create_op_route = api.operation("POST", "/items");
  ASSERT_TRUE(create_op_route.has_value());
  const auto create_req_route = create_op_route->request_body("application/json");
  ASSERT_TRUE(create_req_route.has_value());

  const auto req_ok_doc = make_document(Json::object({{"name", "Gadget"}, {"secret", "s3cr3t"}}));
  const auto req_by_id = create_req_id->decode<ApiItem>(req_ok_doc.root());
  ASSERT_TRUE(req_by_id.has_value());
  EXPECT_EQ(req_by_id.value().name, "Gadget");
  EXPECT_EQ(req_by_id.value().tier, "standard");
  ASSERT_TRUE(req_by_id.value().secret.has_value());
  EXPECT_EQ(*req_by_id.value().secret, "s3cr3t");

  const auto req_custom_tier = make_document(Json::object({{"name", "Gadget"}, {"tier", "pro"}}));
  const auto req_by_route = create_req_route->decode<ApiItem>(req_custom_tier.root());
  ASSERT_TRUE(req_by_route.has_value());
  EXPECT_EQ(req_by_route.value().tier, "pro");

  const auto req_readonly_doc = make_document(Json::object({{"id", 99}, {"name", "Gadget"}}));
  const auto req_ro_id = create_req_id->decode<ApiItem>(req_readonly_doc.root());
  ASSERT_FALSE(req_ro_id.has_value());
  EXPECT_EQ(req_ro_id.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_read_only_property);

  const auto req_ro_route = create_req_route->decode<ApiItem>(req_readonly_doc.root());
  ASSERT_FALSE(req_ro_route.has_value());
  EXPECT_EQ(req_ro_route.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_read_only_property);

  // 3. operation()->response()->decode<T> (both lookups and writeOnly rejection)
  const auto create_resp_id = create_op_id->response(201, "application/json");
  ASSERT_TRUE(create_resp_id.has_value());
  const auto create_resp_route = create_op_route->response(201, "application/json");
  ASSERT_TRUE(create_resp_route.has_value());

  const auto resp_ok_doc = make_document(Json::object({{"id", 7}, {"name", "Gadget"}}));
  const auto resp_by_id = create_resp_id->decode<ApiItem>(resp_ok_doc.root());
  ASSERT_TRUE(resp_by_id.has_value());
  ASSERT_TRUE(resp_by_id.value().id.has_value());
  EXPECT_EQ(*resp_by_id.value().id, 7);
  EXPECT_EQ(resp_by_id.value().name, "Gadget");
  EXPECT_EQ(resp_by_id.value().tier, "standard");

  const auto resp_by_route = create_resp_route->decode<ApiItem>(resp_ok_doc.root());
  ASSERT_TRUE(resp_by_route.has_value());
  EXPECT_EQ(*resp_by_route.value().id, 7);

  const auto resp_writeonly_doc = make_document(Json::object({{"id", 7}, {"name", "Gadget"}, {"secret", "leaked"}}));
  const auto resp_wo_id = create_resp_id->decode<ApiItem>(resp_writeonly_doc.root());
  ASSERT_FALSE(resp_wo_id.has_value());
  EXPECT_EQ(resp_wo_id.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_write_only_property);

  const auto resp_wo_route = create_resp_route->decode<ApiItem>(resp_writeonly_doc.root());
  ASSERT_FALSE(resp_wo_route.has_value());
  EXPECT_EQ(resp_wo_route.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_write_only_property);

  // 4. operation()->request_item()->decode<T> (both lookups, default fallback, and readOnly rejection)
  const auto ingest_op_id = api.operation("ingestLogs");
  ASSERT_TRUE(ingest_op_id.has_value());
  const auto ingest_item_id = ingest_op_id->request_item("application/jsonl");
  ASSERT_TRUE(ingest_item_id.has_value());

  const auto ingest_op_route = api.operation("POST", "/logs");
  ASSERT_TRUE(ingest_op_route.has_value());
  const auto ingest_item_route = ingest_op_route->request_item("application/jsonl; charset=utf-8");
  ASSERT_TRUE(ingest_item_route.has_value());

  const auto log_ok_doc = make_document(Json::object({{"message", "started"}}));
  const auto log_by_id = ingest_item_id->decode<StreamLogItem>(log_ok_doc.root());
  ASSERT_TRUE(log_by_id.has_value());
  EXPECT_FALSE(log_by_id.value().id.has_value());
  EXPECT_EQ(log_by_id.value().message, "started");
  EXPECT_EQ(log_by_id.value().level, "info");

  const auto log_warn_doc = make_document(Json::object({{"message", "low disk"}, {"level", "warn"}}));
  const auto log_by_route = ingest_item_route->decode<StreamLogItem>(log_warn_doc.root());
  ASSERT_TRUE(log_by_route.has_value());
  EXPECT_EQ(log_by_route.value().message, "low disk");
  EXPECT_EQ(log_by_route.value().level, "warn");

  const auto log_ro_doc = make_document(Json::object({{"id", 1}, {"message", "tampered"}}));
  const auto log_ro = ingest_item_id->decode<StreamLogItem>(log_ro_doc.root());
  ASSERT_FALSE(log_ro.has_value());
  EXPECT_EQ(log_ro.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_read_only_property);

  // 5. operation()->response_item()->decode<T> (both lookups and writeOnly rejection)
  const auto stream_op_id = api.operation("streamEvents");
  ASSERT_TRUE(stream_op_id.has_value());
  const auto stream_item_id = stream_op_id->response_item(200, "text/event-stream");
  ASSERT_TRUE(stream_item_id.has_value());

  const auto stream_op_route = api.operation("GET", "/events");
  ASSERT_TRUE(stream_op_route.has_value());
  const auto stream_item_route = stream_op_route->response_item(200, "text/event-stream; charset=utf-8");
  ASSERT_TRUE(stream_item_route.has_value());

  const auto evt_ok_doc = make_document(Json::object({{"seq", 42}, {"type", "heartbeat"}}));
  const auto evt_by_id = stream_item_id->decode<StreamEventItem>(evt_ok_doc.root());
  ASSERT_TRUE(evt_by_id.has_value());
  EXPECT_EQ(evt_by_id.value().seq, 42);
  EXPECT_EQ(evt_by_id.value().type, "heartbeat");
  EXPECT_FALSE(evt_by_id.value().internal_token.has_value());

  const auto evt_by_route = stream_item_route->decode<StreamEventItem>(evt_ok_doc.root());
  ASSERT_TRUE(evt_by_route.has_value());
  EXPECT_EQ(evt_by_route.value().seq, 42);
  EXPECT_EQ(evt_by_route.value().type, "heartbeat");

  const auto evt_wo_doc = make_document(Json::object({{"seq", 43}, {"type", "secret"}, {"internal_token", "tok_xyz"}}));
  const auto evt_wo = stream_item_id->decode<StreamEventItem>(evt_wo_doc.root());
  ASSERT_FALSE(evt_wo.has_value());
  EXPECT_EQ(evt_wo.diagnostics().first_error_code(), oascpp::schema::SchemaError::object_write_only_property);
}

TEST(StaticBinding, unified_field_and_variant_case_work_with_static_macros) {
  constexpr auto f = oascpp::field("label", &UnifiedAlpha::label);
  static_assert(f.name == "label");
  constexpr auto c = oascpp::variant_case<UnifiedAlpha>("alpha");
  static_assert(c.tag == "alpha");

  const auto alpha_doc = make_document(Json::object({{"type", "alpha"}, {"label", "hello"}, {"count", 3}}));
  const auto alpha_res = oascpp::decode<UnifiedVariant>(alpha_doc.root());
  ASSERT_TRUE(alpha_res.has_value());
  ASSERT_TRUE(std::holds_alternative<UnifiedAlpha>(alpha_res.value()));
  EXPECT_EQ(std::get<UnifiedAlpha>(alpha_res.value()).label, "hello");
  EXPECT_EQ(std::get<UnifiedAlpha>(alpha_res.value()).count, 3);

  const auto beta_doc = make_document(Json::object({{"type", "beta"}, {"flag", true}}));
  const auto beta_res = oascpp::decode<UnifiedVariant>(beta_doc.root());
  ASSERT_TRUE(beta_res.has_value());
  ASSERT_TRUE(std::holds_alternative<UnifiedBeta>(beta_res.value()));
  EXPECT_TRUE(std::get<UnifiedBeta>(beta_res.value()).flag);
}

TEST(StaticBinding, decodes_filesystem_paths_and_chrono_values) {
  const auto document = make_document(Json::object({
      {"config_path", "config/runtime.json"},
      {"timeout_ms", 1500},
      {"scale", 1.25},
      {"created_at", "2024-01-02T03:04:05.123456789Z"},
      {"fallback_path", "config/fallback.json"},
      {"intervals", Json::array({2, 3})},
  }));
  const auto decoded = oascpp::decode<static_binding_test::StandardTypesHolder>(document.root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded.value().config_path.generic_string(), "config/runtime.json");
  EXPECT_EQ(decoded.value().timeout.count(), 1500);
  EXPECT_DOUBLE_EQ(decoded.value().scale.count(), 1.25);
  EXPECT_EQ(decoded.value().created_at.time_since_epoch(),
            std::chrono::duration_cast<SystemClock::duration>(std::chrono::seconds(1704164645)) +
                std::chrono::duration_cast<SystemClock::duration>(std::chrono::nanoseconds(123456789)));
  ASSERT_TRUE(decoded.value().fallback_path.has_value());
  EXPECT_EQ(decoded.value().fallback_path->generic_string(), "config/fallback.json");
  ASSERT_EQ(decoded.value().intervals.size(), 2u);
  EXPECT_EQ(decoded.value().intervals[0].count(), 2);
  EXPECT_EQ(decoded.value().intervals[1].count(), 3);
}

TEST(StaticBinding, reports_standard_value_errors_at_field_paths) {
  const auto invalid = make_document(Json::object({
      {"path", 42},
      {"timeout", "fast"},
      {"when", "not-a-date-time"},
  }));
  const auto result = oascpp::decode<static_binding_test::StandardErrorHolder>(invalid.root());
  ASSERT_FALSE(result.has_value());
  const auto& errors = result.diagnostics().errors();
  ASSERT_EQ(errors.size(), 3u);
  EXPECT_EQ(errors[0].instance_path.to_string(), "/path");
  EXPECT_EQ(errors[0].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/timeout");
  EXPECT_EQ(errors[1].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[2].instance_path.to_string(), "/when");
  EXPECT_EQ(errors[2].code, oascpp::CoreError::invalid_value);
}

}  // namespace
