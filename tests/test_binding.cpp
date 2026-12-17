#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <oascpp/binding.hpp>
#include <oascpp/schema/compiler.hpp>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "binding_fixture.hpp"
#include "json_dsl.hpp"

using oascpp_test::Json;
using oascpp_test::make_document;
using oascpp_test::register_user_bindings;
using oascpp_test::User;

TEST(Oascpp, binding_decodes_nested_objects_and_arrays_registered_in_another_cpp) {
  oascpp::Bindings bindings;
  register_user_bindings(bindings);
  auto result = [&bindings] {
    const Json home = Json::object({{"postal-code", 10001}});
    const Json other = Json::object({{"postal-code", 10002}});
    const auto document = make_document(Json::object({
        {"name", "Alice"},
        {"home", home},
        {"addresses", Json::array({home, other})},
        {"scores", Json::array({Json::array({1, 2}), Json::array({3})})},
        {"flags", Json::array({true, false})},
    }));
    return bindings.decode<User>(document.root());
  }();

  EXPECT_TRUE(result.has_value());
  if (!result) {
    return;
  }
  const User user = std::move(result).value();
  EXPECT_EQ(user.name, "Alice");
  EXPECT_EQ(user.home.postcode, 10001);
  EXPECT_EQ(user.addresses.at(1).postcode, 10002);
  EXPECT_EQ(user.scores.at(0).at(1), 2);
  EXPECT_TRUE(!user.office);
  EXPECT_TRUE(user.flags.at(0) && !user.flags.at(1));
}

TEST(Oascpp, binding_reports_nested_field_and_array_element_paths) {
  oascpp::Bindings bindings;
  register_user_bindings(bindings);
  const auto document = make_document(Json::object({
      {"name", "Alice"},
      {"home", Json::object({})},
      {"addresses",
       Json::array({Json::object({{"postal-code", 10001}}), Json::object({{"postal-code", 2147483648LL}})})},
      {"scores", Json::array({Json::array({true})})},
      {"office", nullptr},
      {"flags", Json::array({})},
  }));
  const auto result = bindings.decode<User>(document.root());
  EXPECT_TRUE(!result);
  if (result) {
    return;
  }
  const auto& errors = result.diagnostics().errors();
  EXPECT_EQ(errors.size(), 3u);
  if (errors.size() != 3) {
    return;
  }
  EXPECT_EQ(errors[0].instance_path.to_string(), "/home/postal-code");
  EXPECT_TRUE(errors[0].code == oascpp::CoreError::missing_field);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/addresses/1/postal-code");
  EXPECT_TRUE(errors[1].code == oascpp::CoreError::invalid_value);
  EXPECT_EQ(errors[2].instance_path.to_string(), "/scores/0/0");
  EXPECT_TRUE(errors[2].code == oascpp::schema::SchemaError::type_mismatch);
}

TEST(Oascpp, binding_checks_integer_limits_and_missing_registration) {
  const oascpp::Bindings bindings;
  oascpp::DocumentBuilder builder;
  static_cast<void>(builder.make_unsigned(std::numeric_limits<std::uint64_t>::max()));
  const auto high = builder.finish();
  const auto wide = bindings.decode<std::uint64_t>(high.root());
  EXPECT_TRUE(wide && wide.value() == std::numeric_limits<std::uint64_t>::max());
  EXPECT_TRUE(!bindings.decode<std::int64_t>(high.root()));

  const auto exact = make_document(Json(-9223372036854775808.0));
  const auto low = bindings.decode<std::int64_t>(exact.root());
  EXPECT_TRUE(low && low.value() == std::numeric_limits<std::int64_t>::lowest());
  const auto above = make_document(Json(9223372036854775808.0));
  EXPECT_TRUE(!bindings.decode<std::int64_t>(above.root()));

  const auto object = make_document(Json::object({}));
  const auto missing = bindings.decode<User>(object.root());
  EXPECT_TRUE(!missing && missing.diagnostics().first_error_code() == oascpp::BindingError::not_registered);
}

namespace {

struct MapHolder {
  std::map<std::string, int> counts;
  std::unordered_map<std::string, std::string> labels;
};

enum class PetStatus {
  available,
  pending,
  sold,
};

enum class UnregisteredEnum {
  first,
  second,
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

}  // namespace

TEST(Oascpp, binding_decodes_maps_and_reports_member_error_paths) {
  oascpp::Bindings bindings;
  const auto reg = bindings.bind<MapHolder>(oascpp::field("counts", &MapHolder::counts),
                                            oascpp::field("labels", &MapHolder::labels));
  EXPECT_TRUE(reg.has_value());

  const auto valid_doc = make_document(Json::object({
      {"counts", Json::object({{"apples", 3}, {"oranges", 5}})},
      {"labels", Json::object({{"env", "prod"}, {"tier", "gold"}})},
  }));
  const auto decoded = bindings.decode<MapHolder>(valid_doc.root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded.value().counts.size(), 2u);
  EXPECT_EQ(decoded.value().counts.at("apples"), 3);
  EXPECT_EQ(decoded.value().counts.at("oranges"), 5);
  EXPECT_EQ(decoded.value().labels.size(), 2u);
  EXPECT_EQ(decoded.value().labels.at("env"), "prod");
  EXPECT_EQ(decoded.value().labels.at("tier"), "gold");

  const auto invalid_doc = make_document(Json::object({
      {"counts", Json::object({{"good", 1}, {"bad", "not-an-int"}})},
      {"labels", Json::array({})},
  }));
  const auto failed = bindings.decode<MapHolder>(invalid_doc.root());
  ASSERT_FALSE(failed.has_value());
  const auto& errors = failed.diagnostics().errors();
  ASSERT_EQ(errors.size(), 2u);
  EXPECT_EQ(errors[0].instance_path.to_string(), "/counts/bad");
  EXPECT_EQ(errors[0].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/labels");
  EXPECT_EQ(errors[1].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(Oascpp, binding_decodes_enums_and_reports_errors) {
  oascpp::Bindings bindings;
  const auto enum_reg = bindings.bind_enum<PetStatus>({
      {"available", PetStatus::available},
      {"pending", PetStatus::pending},
      {"sold", PetStatus::sold},
  });
  EXPECT_TRUE(enum_reg.has_value());
  const auto pet_reg = bindings.bind<Pet>(oascpp::field("name", &Pet::name), oascpp::field("status", &Pet::status));
  EXPECT_TRUE(pet_reg.has_value());

  const auto valid_doc = make_document(Json::object({{"name", "Fido"}, {"status", "pending"}}));
  const auto ok = bindings.decode<Pet>(valid_doc.root());
  ASSERT_TRUE(ok.has_value());
  EXPECT_EQ(ok.value().name, "Fido");
  EXPECT_EQ(ok.value().status, PetStatus::pending);

  const auto unknown_doc = make_document(Json::object({{"name", "Fido"}, {"status", "adopted"}}));
  const auto unknown = bindings.decode<Pet>(unknown_doc.root());
  ASSERT_FALSE(unknown.has_value());
  ASSERT_EQ(unknown.diagnostics().errors().size(), 1u);
  EXPECT_EQ(unknown.diagnostics().errors()[0].instance_path.to_string(), "/status");
  EXPECT_EQ(unknown.diagnostics().errors()[0].code, oascpp::schema::SchemaError::enum_mismatch);

  const auto non_string_doc = make_document(Json::object({{"name", "Fido"}, {"status", 42}}));
  const auto non_string = bindings.decode<Pet>(non_string_doc.root());
  ASSERT_FALSE(non_string.has_value());
  ASSERT_EQ(non_string.diagnostics().errors().size(), 1u);
  EXPECT_EQ(non_string.diagnostics().errors()[0].instance_path.to_string(), "/status");
  EXPECT_EQ(non_string.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);

  const auto unreg_doc = make_document(Json("first"));
  const auto unreg = bindings.decode<UnregisteredEnum>(unreg_doc.root());
  ASSERT_FALSE(unreg.has_value());
  EXPECT_EQ(unreg.diagnostics().first_error_code(), oascpp::BindingError::not_registered);
}

TEST(Oascpp, shared_bindings_decode_concurrently) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind_enum<PetStatus>(
                      {{"available", PetStatus::available}, {"pending", PetStatus::pending}, {"sold", PetStatus::sold}})
                  .has_value());
  ASSERT_TRUE(bindings.bind<Pet>(oascpp::field("name", &Pet::name), oascpp::field("status", &Pet::status)).has_value());
  ASSERT_TRUE(bindings.verify<Pet>().has_value());

  const auto document = make_document(Json::object({{"name", "Fido"}, {"status", "pending"}}));
  const oascpp::Bindings& shared = bindings;
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  threads.reserve(8);
  for (int worker = 0; worker < 8; ++worker) {
    threads.emplace_back([&shared, &document, &failures]() {
      for (int iteration = 0; iteration < 200; ++iteration) {
        const auto decoded = shared.decode<Pet>(document.root());
        if (!decoded.has_value() || decoded.value().name != "Fido" || decoded.value().status != PetStatus::pending) {
          ++failures;
        }
      }
    });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
  EXPECT_EQ(failures.load(), 0);
}

TEST(Oascpp, binding_decodes_custom_types_including_optional) {
  oascpp::Bindings bindings;
  const auto custom_reg = bindings.bind_custom<CustomTag>([](oascpp::ValueView input) -> oascpp::Result<CustomTag> {
    if (!input.is_string()) {
      return oascpp::Error{oascpp::schema::SchemaError::type_mismatch, "expected prefix:value string"};
    }
    const std::string_view text = input.as_string();
    const std::size_t colon = text.find(':');
    if (colon == std::string_view::npos) {
      return oascpp::Error{oascpp::CoreError::invalid_value, "missing ':' separator"};
    }
    return CustomTag{std::string(text.substr(0, colon)), std::string(text.substr(colon + 1))};
  });
  EXPECT_TRUE(custom_reg.has_value());

  const auto item_reg = bindings.bind<TaggedItem>(oascpp::field("primary", &TaggedItem::primary),
                                                  oascpp::field("secondary", &TaggedItem::secondary));
  EXPECT_TRUE(item_reg.has_value());

  // Both present
  const auto present_doc = make_document(Json::object({{"primary", "env:prod"}, {"secondary", "team:core"}}));
  const auto present = bindings.decode<TaggedItem>(present_doc.root());
  ASSERT_TRUE(present.has_value());
  EXPECT_EQ(present.value().primary.prefix, "env");
  EXPECT_EQ(present.value().primary.value, "prod");
  ASSERT_TRUE(present.value().secondary.has_value());
  EXPECT_EQ(present.value().secondary->prefix, "team");
  EXPECT_EQ(present.value().secondary->value, "core");

  // Optional missing -> std::nullopt
  const auto missing_opt_doc = make_document(Json::object({{"primary", "env:dev"}}));
  const auto missing_opt = bindings.decode<TaggedItem>(missing_opt_doc.root());
  ASSERT_TRUE(missing_opt.has_value());
  EXPECT_FALSE(missing_opt.value().secondary.has_value());

  // Optional null -> std::nullopt
  const auto null_opt_doc = make_document(Json::object({{"primary", "env:dev"}, {"secondary", nullptr}}));
  const auto null_opt = bindings.decode<TaggedItem>(null_opt_doc.root());
  ASSERT_TRUE(null_opt.has_value());
  EXPECT_FALSE(null_opt.value().secondary.has_value());

  // Invalid custom value -> type_mismatch
  const auto bad_type_doc = make_document(Json::object({{"primary", 123}}));
  const auto bad_type = bindings.decode<TaggedItem>(bad_type_doc.root());
  ASSERT_FALSE(bad_type.has_value());
  ASSERT_EQ(bad_type.diagnostics().errors().size(), 1u);
  EXPECT_EQ(bad_type.diagnostics().errors()[0].instance_path.to_string(), "/primary");
  EXPECT_EQ(bad_type.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(Oascpp, binding_returns_error_on_duplicate_registration) {
  oascpp::Bindings bindings;
  EXPECT_TRUE(bindings.bind<Pet>(oascpp::field("name", &Pet::name)).has_value());
  const auto dup_struct = bindings.bind<Pet>(oascpp::field("name", &Pet::name));
  EXPECT_FALSE(dup_struct.has_value());
  EXPECT_EQ(dup_struct.error().code, oascpp::CoreError::invalid_value);

  const auto dup_custom_over_struct =
      bindings.bind_custom<Pet>([](oascpp::ValueView) -> oascpp::Result<Pet> { return Pet{}; });
  EXPECT_FALSE(dup_custom_over_struct.has_value());
  EXPECT_EQ(dup_custom_over_struct.error().code, oascpp::CoreError::invalid_value);

  EXPECT_TRUE(bindings.bind_enum<PetStatus>({{"available", PetStatus::available}}).has_value());
  const auto dup_enum = bindings.bind_enum<PetStatus>({{"sold", PetStatus::sold}});
  EXPECT_FALSE(dup_enum.has_value());
  EXPECT_EQ(dup_enum.error().code, oascpp::CoreError::invalid_value);

  oascpp::Bindings enum_bindings;
  const auto empty_enum_name = enum_bindings.bind_enum<PetStatus>({{"", PetStatus::available}});
  EXPECT_FALSE(empty_enum_name.has_value());
  EXPECT_EQ(empty_enum_name.error().code, oascpp::CoreError::invalid_value);
  const auto duplicate_enum_name =
      enum_bindings.bind_enum<PetStatus>({{"available", PetStatus::available}, {"available", PetStatus::pending}});
  EXPECT_FALSE(duplicate_enum_name.has_value());
  EXPECT_EQ(duplicate_enum_name.error().code, oascpp::CoreError::invalid_value);
  // A rejected registration must not leave a partial binding behind.
  EXPECT_TRUE(enum_bindings.bind_enum<PetStatus>({{"available", PetStatus::available}}).has_value());

  EXPECT_TRUE(
      bindings.bind_custom<CustomTag>([](oascpp::ValueView) -> oascpp::Result<CustomTag> { return CustomTag{}; })
          .has_value());
  const auto dup_custom =
      bindings.bind_custom<CustomTag>([](oascpp::ValueView) -> oascpp::Result<CustomTag> { return CustomTag{}; });
  EXPECT_FALSE(dup_custom.has_value());
  EXPECT_EQ(dup_custom.error().code, oascpp::CoreError::invalid_value);

  const auto dup_struct_over_custom = bindings.bind<CustomTag>(oascpp::field("prefix", &CustomTag::prefix));
  EXPECT_FALSE(dup_struct_over_custom.has_value());
  EXPECT_EQ(dup_struct_over_custom.error().code, oascpp::CoreError::invalid_value);
}

TEST(Oascpp, decode_result_static_factories) {
  const auto ok = oascpp::DecodeResult<int>::from_value(42);
  EXPECT_TRUE(ok.has_value());
  EXPECT_TRUE(static_cast<bool>(ok));
  EXPECT_EQ(ok.value(), 42);

  oascpp::ValidationResult errors;
  oascpp::ValidationError err;
  err.code = oascpp::schema::SchemaError::type_mismatch;
  err.message = "bad value";
  oascpp::detail::ValidationResultAccess::add_error(errors, std::move(err));

  const auto fail = oascpp::DecodeResult<int>::from_diagnostics(std::move(errors));
  EXPECT_FALSE(fail.has_value());
  EXPECT_FALSE(static_cast<bool>(fail));
  EXPECT_EQ(fail.diagnostics().first_error_code(), oascpp::schema::SchemaError::type_mismatch);
}

TEST(Oascpp, binding_decodes_discriminated_variant_and_reports_errors) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<Cat>(oascpp::field("name", &Cat::name), oascpp::field("lives", &Cat::lives)).has_value());
  ASSERT_TRUE(
      bindings.bind<Dog>(oascpp::field("name", &Dog::name), oascpp::field("good_boy", &Dog::good_boy)).has_value());
  // Duplicate discriminator tag returns invalid_value
  oascpp::Bindings dup_tag_bindings;
  const auto dup_tag = dup_tag_bindings.bind_variant<PetVariant>("petType", oascpp::variant_case<Cat>("pet"),
                                                                 oascpp::variant_case<Dog>("pet"));
  EXPECT_FALSE(dup_tag.has_value());
  EXPECT_EQ(dup_tag.error().code, oascpp::CoreError::invalid_value);

  ASSERT_TRUE(
      bindings.bind_variant<PetVariant>("petType", oascpp::variant_case<Cat>("cat"), oascpp::variant_case<Dog>("dog"))
          .has_value());

  // Duplicate variant registration returns invalid_value
  const auto dup = bindings.bind_variant<PetVariant>("petType", oascpp::variant_case<Cat>("cat"));
  EXPECT_FALSE(dup.has_value());
  EXPECT_EQ(dup.error().code, oascpp::CoreError::invalid_value);

  // Valid Cat
  const auto cat_doc = make_document(Json::object({{"petType", "cat"}, {"name", "Whiskers"}, {"lives", 9}}));
  const auto cat_res = bindings.decode<PetVariant>(cat_doc.root());
  ASSERT_TRUE(cat_res.has_value());
  ASSERT_TRUE(std::holds_alternative<Cat>(cat_res.value()));
  EXPECT_EQ(std::get<Cat>(cat_res.value()).name, "Whiskers");
  EXPECT_EQ(std::get<Cat>(cat_res.value()).lives, 9);

  // Valid Dog
  const auto dog_doc = make_document(Json::object({{"petType", "dog"}, {"name", "Rex"}, {"good_boy", true}}));
  const auto dog_res = bindings.decode<PetVariant>(dog_doc.root());
  ASSERT_TRUE(dog_res.has_value());
  ASSERT_TRUE(std::holds_alternative<Dog>(dog_res.value()));
  EXPECT_EQ(std::get<Dog>(dog_res.value()).name, "Rex");
  EXPECT_TRUE(std::get<Dog>(dog_res.value()).good_boy);

  // Non-object input
  const auto non_obj_doc = make_document(Json("cat"));
  const auto non_obj_res = bindings.decode<PetVariant>(non_obj_doc.root());
  ASSERT_FALSE(non_obj_res.has_value());
  ASSERT_EQ(non_obj_res.diagnostics().errors().size(), 1u);
  EXPECT_EQ(non_obj_res.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);

  // Missing discriminator
  const auto missing_disc_doc = make_document(Json::object({{"name", "Ghost"}}));
  const auto missing_disc = bindings.decode<PetVariant>(missing_disc_doc.root());
  ASSERT_FALSE(missing_disc.has_value());
  ASSERT_EQ(missing_disc.diagnostics().errors().size(), 1u);
  EXPECT_EQ(missing_disc.diagnostics().errors()[0].instance_path.to_string(), "/petType");
  EXPECT_EQ(missing_disc.diagnostics().errors()[0].code, oascpp::CoreError::missing_field);

  // Non-string discriminator
  const auto non_str_disc_doc = make_document(Json::object({{"petType", 42}, {"name", "Bot"}}));
  const auto non_str_disc = bindings.decode<PetVariant>(non_str_disc_doc.root());
  ASSERT_FALSE(non_str_disc.has_value());
  ASSERT_EQ(non_str_disc.diagnostics().errors().size(), 1u);
  EXPECT_EQ(non_str_disc.diagnostics().errors()[0].instance_path.to_string(), "/petType");
  EXPECT_EQ(non_str_disc.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);

  // Unknown discriminator value
  const auto unknown_disc_doc = make_document(Json::object({{"petType", "bird"}, {"name", "Tweety"}}));
  const auto unknown_disc = bindings.decode<PetVariant>(unknown_disc_doc.root());
  ASSERT_FALSE(unknown_disc.has_value());
  ASSERT_EQ(unknown_disc.diagnostics().errors().size(), 1u);
  EXPECT_EQ(unknown_disc.diagnostics().errors()[0].instance_path.to_string(), "/petType");
  EXPECT_EQ(unknown_disc.diagnostics().errors()[0].code, oascpp::schema::SchemaError::enum_mismatch);

  // Field error inside matched Cat branch
  const auto bad_cat_doc = make_document(Json::object({{"petType", "cat"}, {"name", "Mittens"}, {"lives", "nine"}}));
  const auto bad_cat = bindings.decode<PetVariant>(bad_cat_doc.root());
  ASSERT_FALSE(bad_cat.has_value());
  ASSERT_EQ(bad_cat.diagnostics().errors().size(), 1u);
  EXPECT_EQ(bad_cat.diagnostics().errors()[0].instance_path.to_string(), "/lives");
  EXPECT_EQ(bad_cat.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
}

TEST(Oascpp, binding_decodes_discriminated_variant_with_default_fallback) {
  auto verify_fallback = [](const oascpp::Bindings& bindings) {
    // Explicit "cat" -> Cat
    const auto cat_doc = make_document(Json::object({{"petType", "cat"}, {"name", "Whiskers"}, {"lives", 9}}));
    const auto cat_res = bindings.decode<PetWithFallback>(cat_doc.root());
    ASSERT_TRUE(cat_res.has_value());
    ASSERT_TRUE(std::holds_alternative<Cat>(cat_res.value()));
    EXPECT_EQ(std::get<Cat>(cat_res.value()).name, "Whiskers");
    EXPECT_EQ(std::get<Cat>(cat_res.value()).lives, 9);

    // Missing "petType" -> falls back to GenericPet
    const auto missing_doc = make_document(Json::object({{"name", "Mystery"}}));
    const auto missing_res = bindings.decode<PetWithFallback>(missing_doc.root());
    ASSERT_TRUE(missing_res.has_value());
    ASSERT_TRUE(std::holds_alternative<GenericPet>(missing_res.value()));
    EXPECT_EQ(std::get<GenericPet>(missing_res.value()).name, "Mystery");

    // Unknown "petType": "lizard" -> falls back to GenericPet
    const auto unknown_doc = make_document(Json::object({{"petType", "lizard"}, {"name", "Spike"}}));
    const auto unknown_res = bindings.decode<PetWithFallback>(unknown_doc.root());
    ASSERT_TRUE(unknown_res.has_value());
    ASSERT_TRUE(std::holds_alternative<GenericPet>(unknown_res.value()));
    EXPECT_EQ(std::get<GenericPet>(unknown_res.value()).name, "Spike");

    // Non-string "petType": 123 -> still fails with type_mismatch at /petType
    const auto non_str_doc = make_document(Json::object({{"petType", 123}, {"name", "Bot"}}));
    const auto non_str_res = bindings.decode<PetWithFallback>(non_str_doc.root());
    ASSERT_FALSE(non_str_res.has_value());
    ASSERT_EQ(non_str_res.diagnostics().errors().size(), 1u);
    EXPECT_EQ(non_str_res.diagnostics().errors()[0].instance_path.to_string(), "/petType");
    EXPECT_EQ(non_str_res.diagnostics().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
  };

  // variant_default last
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings.bind<Cat>(oascpp::field("name", &Cat::name), oascpp::field("lives", &Cat::lives)).has_value());
    ASSERT_TRUE(
        bindings.bind<Dog>(oascpp::field("name", &Dog::name), oascpp::field("good_boy", &Dog::good_boy)).has_value());
    ASSERT_TRUE(bindings.bind<GenericPet>(oascpp::field("name", &GenericPet::name)).has_value());
    ASSERT_TRUE(bindings
                    .bind_variant<PetWithFallback>("petType", oascpp::variant_case<Cat>("cat"),
                                                   oascpp::variant_case<Dog>("dog"),
                                                   oascpp::variant_default<GenericPet>())
                    .has_value());
    verify_fallback(bindings);
  }

  // variant_default first
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings.bind<Cat>(oascpp::field("name", &Cat::name), oascpp::field("lives", &Cat::lives)).has_value());
    ASSERT_TRUE(
        bindings.bind<Dog>(oascpp::field("name", &Dog::name), oascpp::field("good_boy", &Dog::good_boy)).has_value());
    ASSERT_TRUE(bindings.bind<GenericPet>(oascpp::field("name", &GenericPet::name)).has_value());
    ASSERT_TRUE(bindings
                    .bind_variant<PetWithFallback>("petType", oascpp::variant_default<GenericPet>(),
                                                   oascpp::variant_case<Cat>("cat"), oascpp::variant_case<Dog>("dog"))
                    .has_value());
    verify_fallback(bindings);
  }
}

TEST(Oascpp, binding_decodes_generic_one_of_variant) {
  const oascpp::Bindings bindings;
  using IntOrString = std::variant<int, std::string>;

  const auto int_doc = make_document(Json(42));
  const auto int_res = bindings.decode<IntOrString>(int_doc.root());
  ASSERT_TRUE(int_res.has_value());
  ASSERT_TRUE(std::holds_alternative<int>(int_res.value()));
  EXPECT_EQ(std::get<int>(int_res.value()), 42);

  const auto str_doc = make_document(Json("hello"));
  const auto str_res = bindings.decode<IntOrString>(str_doc.root());
  ASSERT_TRUE(str_res.has_value());
  ASSERT_TRUE(std::holds_alternative<std::string>(str_res.value()));
  EXPECT_EQ(std::get<std::string>(str_res.value()), "hello");

  const auto bool_doc = make_document(Json(true));
  const auto bool_res = bindings.decode<IntOrString>(bool_doc.root());
  ASSERT_FALSE(bool_res.has_value());
  ASSERT_EQ(bool_res.diagnostics().errors().size(), 1u);
  EXPECT_EQ(bool_res.diagnostics().errors()[0].code, oascpp::schema::SchemaError::composition_one_of);
}

TEST(Oascpp, binding_rejects_ambiguous_one_of_variant) {
  const oascpp::Bindings bindings;
  using IntOrDouble = std::variant<int, double>;

  const auto int_doc = make_document(Json(5));
  const auto res = bindings.decode<IntOrDouble>(int_doc.root());
  ASSERT_FALSE(res.has_value());
  ASSERT_EQ(res.diagnostics().errors().size(), 1u);
  EXPECT_EQ(res.diagnostics().errors()[0].code, oascpp::schema::SchemaError::composition_one_of);
}

namespace {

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

}  // namespace

TEST(Oascpp, binding_applies_top_level_and_nested_schema_defaults) {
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

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<NestedRetryConfig>(oascpp::field("retries", &NestedRetryConfig::retries)).has_value());
  ASSERT_TRUE(bindings
                  .bind<ConfigDefaults>(oascpp::field("host", &ConfigDefaults::host),
                                        oascpp::field("port", &ConfigDefaults::port),
                                        oascpp::field("nested", &ConfigDefaults::nested))
                  .has_value());

  const auto empty_input = make_document(Json::object({}));
  const auto decoded = bindings.decode<ConfigDefaults>(empty_input.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded.value().host, "localhost");
  EXPECT_EQ(decoded.value().port, 8080);
  EXPECT_EQ(decoded.value().nested.retries, 3);

  // Explicit input values override schema defaults.
  const auto partial_input = make_document(Json::object({
      {"host", "example.com"},
      {"nested", Json::object({{"retries", 7}})},
  }));
  const auto partial = bindings.decode<ConfigDefaults>(partial_input.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(partial.has_value());
  EXPECT_EQ(partial.value().host, "example.com");
  EXPECT_EQ(partial.value().port, 8080);
  EXPECT_EQ(partial.value().nested.retries, 7);
}

TEST(Oascpp, binding_applies_schema_default_from_ref_target) {
  const auto schema_doc = make_document(Json::object({
      {"$defs", Json::object({
                    {"Port", Json::object({{"type", "integer"}, {"default", 8080}})},
                    {"Retry", Json::object({
                                  {"type", "object"},
                                  {"default", Json::object({})},
                                  {"properties", Json::object({
                                                     {"retries", Json::object({{"type", "integer"}, {"default", 5}})},
                                                 })},
                              })},
                })},
      {"type", "object"},
      {"properties", Json::object({
                         {"host", Json::object({{"type", "string"}, {"default", "127.0.0.1"}})},
                         {"port", Json::object({{"$ref", "#/$defs/Port"}})},
                         {"nested", Json::object({{"$ref", "#/$defs/Retry"}})},
                     })},
  }));
  const auto compiled = oascpp::schema::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value());

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<NestedRetryConfig>(oascpp::field("retries", &NestedRetryConfig::retries)).has_value());
  ASSERT_TRUE(bindings
                  .bind<ConfigDefaults>(oascpp::field("host", &ConfigDefaults::host),
                                        oascpp::field("port", &ConfigDefaults::port),
                                        oascpp::field("nested", &ConfigDefaults::nested))
                  .has_value());

  const auto empty_input = make_document(Json::object({}));
  const auto decoded = bindings.decode<ConfigDefaults>(empty_input.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded.value().host, "127.0.0.1");
  EXPECT_EQ(decoded.value().port, 8080);
  EXPECT_EQ(decoded.value().nested.retries, 5);
}

TEST(Oascpp, binding_applies_schema_default_from_property_composition) {
  const auto nested_default = Json::object({
      {"type", "object"},
      {"default", Json::object({})},
      {"properties", Json::object({{"retries", Json::object({{"type", "integer"}, {"default", 4}})}})},
  });
  const auto schema_doc = make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"host", Json::object({{"allOf", Json::array({
                                                Json::object({{"type", "string"}}),
                                                Json::object({{"default", "composed.local"}}),
                                            })}})},
           {"port", Json::object({{"anyOf", Json::array({
                                                Json::object({{"type", "integer"}, {"default", 9090}}),
                                                Json::object({{"type", "null"}}),
                                            })}})},
           {"nested", Json::object({{"oneOf", Json::array({nested_default, Json::object({{"type", "null"}})})}})},
       })},
  }));
  const auto compiled = oascpp::schema::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<NestedRetryConfig>(oascpp::field("retries", &NestedRetryConfig::retries)).has_value());
  ASSERT_TRUE(bindings
                  .bind<ConfigDefaults>(oascpp::field("host", &ConfigDefaults::host),
                                        oascpp::field("port", &ConfigDefaults::port),
                                        oascpp::field("nested", &ConfigDefaults::nested))
                  .has_value());

  const auto empty_input = make_document(Json::object({}));
  const auto decoded = bindings.decode<ConfigDefaults>(empty_input.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(decoded.has_value()) << decoded.diagnostics().summary();
  EXPECT_EQ(decoded.value().host, "composed.local");
  EXPECT_EQ(decoded.value().port, 9090);
  EXPECT_EQ(decoded.value().nested.retries, 4);
}

TEST(Oascpp, binding_applies_schema_default_to_optional_only_when_missing) {
  const auto schema_doc = make_document(Json::object({
      {"type", "object"},
      {"properties", Json::object({
                         {"timeout", Json::object({{"type", Json::array({"integer", "null"})}, {"default", 30}})},
                     })},
  }));
  const auto compiled = oascpp::schema::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value());

  oascpp::Bindings bindings;
  ASSERT_TRUE(
      bindings.bind<OptionalDefaultConfig>(oascpp::field("timeout", &OptionalDefaultConfig::timeout)).has_value());

  // Missing field receives schema default.
  const auto missing_doc = make_document(Json::object({}));
  const auto missing_res =
      bindings.decode<OptionalDefaultConfig>(missing_doc.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(missing_res.has_value());
  ASSERT_TRUE(missing_res.value().timeout.has_value());
  EXPECT_EQ(*missing_res.value().timeout, 30);

  // Explicit null yields std::nullopt rather than falling back to default.
  const auto null_doc = make_document(Json::object({{"timeout", nullptr}}));
  const auto null_res =
      bindings.decode<OptionalDefaultConfig>(null_doc.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(null_res.has_value());
  EXPECT_FALSE(null_res.value().timeout.has_value());
}

TEST(Oascpp, binding_respects_apply_defaults_false_option) {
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

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<NestedRetryConfig>(oascpp::field("retries", &NestedRetryConfig::retries)).has_value());
  ASSERT_TRUE(bindings
                  .bind<ConfigDefaults>(oascpp::field("host", &ConfigDefaults::host),
                                        oascpp::field("port", &ConfigDefaults::port),
                                        oascpp::field("nested", &ConfigDefaults::nested))
                  .has_value());

  const auto empty_input = make_document(Json::object({}));
  const auto disabled = bindings.decode<ConfigDefaults>(empty_input.root(), compiled.value(), compiled.value().root(),
                                                        oascpp::DecodeOptions{false});
  ASSERT_FALSE(disabled.has_value());
  ASSERT_EQ(disabled.diagnostics().errors().size(), 3u);
  EXPECT_EQ(disabled.diagnostics().errors()[0].code, oascpp::CoreError::missing_field);
  EXPECT_EQ(disabled.diagnostics().errors()[0].instance_path.to_string(), "/host");
  EXPECT_EQ(disabled.diagnostics().errors()[1].code, oascpp::CoreError::missing_field);
  EXPECT_EQ(disabled.diagnostics().errors()[1].instance_path.to_string(), "/port");
  EXPECT_EQ(disabled.diagnostics().errors()[2].code, oascpp::CoreError::missing_field);
  EXPECT_EQ(disabled.diagnostics().errors()[2].instance_path.to_string(), "/nested");
}

TEST(Oascpp, binding_propagates_schema_defaults_into_vectors_and_maps) {
  const auto schema_doc = make_document(Json::object({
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
  const auto compiled = oascpp::schema::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value());

  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings.bind<NestedRetryConfig>(oascpp::field("retries", &NestedRetryConfig::retries)).has_value());
  ASSERT_TRUE(bindings
                  .bind<ContainerDefaultsConfig>(oascpp::field("items", &ContainerDefaultsConfig::items),
                                                 oascpp::field("by_name", &ContainerDefaultsConfig::by_name))
                  .has_value());

  const auto input_doc = make_document(Json::object({
      {"items", Json::array({Json::object({}), Json::object({{"retries", 9}})})},
      {"by_name", Json::object({{"alpha", Json::object({})}, {"beta", Json::object({{"retries", 2}})}})},
  }));
  const auto decoded =
      bindings.decode<ContainerDefaultsConfig>(input_doc.root(), compiled.value(), compiled.value().root());
  ASSERT_TRUE(decoded.has_value());
  ASSERT_EQ(decoded.value().items.size(), 2u);
  EXPECT_EQ(decoded.value().items[0].retries, 4);
  EXPECT_EQ(decoded.value().items[1].retries, 9);
  ASSERT_EQ(decoded.value().by_name.size(), 2u);
  EXPECT_EQ(decoded.value().by_name.at("alpha").retries, 6);
  EXPECT_EQ(decoded.value().by_name.at("beta").retries, 2);
}

namespace {

struct VerifyLeaf {
  int id = 0;
};

struct VerifyVecHolder {
  std::vector<VerifyLeaf> leaves;
};

struct VerifyOptEnumHolder {
  std::optional<PetStatus> status;
};

struct VerifyTreeNode {
  std::string name;
  std::vector<VerifyTreeNode> children;
};

struct VerifyOneOfHolder {
  std::variant<Cat, Dog> pet;
};

struct LifetimeStruct {
  std::string value;
};

struct LifetimeAltA {
  int a = 0;
};

struct LifetimeAltB {
  std::string b;
};

using LifetimeVariant = std::variant<LifetimeAltA, LifetimeAltB>;

}  // namespace

TEST(Oascpp, binding_verify_checks_registered_and_unregistered_graphs) {
  // 1. Unregistered root struct
  {
    const oascpp::Bindings bindings;
    const auto res = bindings.verify<VerifyLeaf>();
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, oascpp::BindingError::not_registered);
  }

  // 2. Unregistered nested struct inside std::vector
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings.bind<VerifyVecHolder>(oascpp::field("leaves", &VerifyVecHolder::leaves)).has_value());
    const auto missing = bindings.verify<VerifyVecHolder>();
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().code, oascpp::BindingError::not_registered);

    ASSERT_TRUE(bindings.bind<VerifyLeaf>(oascpp::field("id", &VerifyLeaf::id)).has_value());
    const auto ok = bindings.verify<VerifyVecHolder>();
    EXPECT_TRUE(ok.has_value());
  }

  // 3. Unregistered enum inside std::optional
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings.bind<VerifyOptEnumHolder>(oascpp::field("status", &VerifyOptEnumHolder::status)).has_value());
    const auto missing = bindings.verify<VerifyOptEnumHolder>();
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().code, oascpp::BindingError::not_registered);

    ASSERT_TRUE(bindings.bind_enum<PetStatus>({{"available", PetStatus::available}}).has_value());
    const auto ok = bindings.verify<VerifyOptEnumHolder>();
    EXPECT_TRUE(ok.has_value());
  }

  // 4. Unregistered variant alternative (discriminated variant)
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings.bind<Cat>(oascpp::field("name", &Cat::name), oascpp::field("lives", &Cat::lives)).has_value());
    ASSERT_TRUE(
        bindings.bind_variant<PetVariant>("petType", oascpp::variant_case<Cat>("cat"), oascpp::variant_case<Dog>("dog"))
            .has_value());
    const auto missing = bindings.verify<PetVariant>();
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().code, oascpp::BindingError::not_registered);

    ASSERT_TRUE(
        bindings.bind<Dog>(oascpp::field("name", &Dog::name), oascpp::field("good_boy", &Dog::good_boy)).has_value());
    const auto ok = bindings.verify<PetVariant>();
    EXPECT_TRUE(ok.has_value());
  }

  // 5. Unregistered variant alternative (generic oneOf fallback)
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings.bind<Cat>(oascpp::field("name", &Cat::name), oascpp::field("lives", &Cat::lives)).has_value());
    ASSERT_TRUE(bindings.bind<VerifyOneOfHolder>(oascpp::field("pet", &VerifyOneOfHolder::pet)).has_value());
    const auto missing = bindings.verify<VerifyOneOfHolder>();
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().code, oascpp::BindingError::not_registered);

    ASSERT_TRUE(
        bindings.bind<Dog>(oascpp::field("name", &Dog::name), oascpp::field("good_boy", &Dog::good_boy)).has_value());
    const auto ok = bindings.verify<VerifyOneOfHolder>();
    EXPECT_TRUE(ok.has_value());
  }

  // 6. Recursive struct (std::vector<VerifyTreeNode>) terminates cleanly
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings
                    .bind<VerifyTreeNode>(oascpp::field("name", &VerifyTreeNode::name),
                                          oascpp::field("children", &VerifyTreeNode::children))
                    .has_value());
    const auto ok = bindings.verify<VerifyTreeNode>();
    EXPECT_TRUE(ok.has_value());
  }

  // 7. Custom-bound type
  {
    oascpp::Bindings bindings;
    ASSERT_TRUE(bindings
                    .bind<TaggedItem>(oascpp::field("primary", &TaggedItem::primary),
                                      oascpp::field("secondary", &TaggedItem::secondary))
                    .has_value());
    const auto missing = bindings.verify<TaggedItem>();
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().code, oascpp::BindingError::not_registered);

    ASSERT_TRUE(
        bindings.bind_custom<CustomTag>([](oascpp::ValueView) -> oascpp::Result<CustomTag> { return CustomTag{}; })
            .has_value());
    const auto ok = bindings.verify<TaggedItem>();
    EXPECT_TRUE(ok.has_value());
  }
}

TEST(Oascpp, binding_copies_temporary_field_and_variant_case_strings) {
  oascpp::Bindings bindings;
  const std::string expected_field_name(64, 'f');
  const std::string expected_disc_prop(64, 'p');
  const std::string expected_tag_a(64, 'a');
  const std::string expected_tag_b(64, 'b');

  {
    std::string temp_field = expected_field_name;
    std::string temp_disc = expected_disc_prop;
    std::string temp_tag_a = expected_tag_a;
    std::string temp_tag_b = expected_tag_b;
    std::string temp_a_field(64, 'x');
    std::string temp_b_field(64, 'y');

    ASSERT_TRUE(bindings.bind<LifetimeStruct>(oascpp::field(temp_field, &LifetimeStruct::value)).has_value());
    ASSERT_TRUE(bindings.bind<LifetimeAltA>(oascpp::field(temp_a_field, &LifetimeAltA::a)).has_value());
    ASSERT_TRUE(bindings.bind<LifetimeAltB>(oascpp::field(temp_b_field, &LifetimeAltB::b)).has_value());
    ASSERT_TRUE(bindings
                    .bind_variant<LifetimeVariant>(temp_disc, oascpp::variant_case<LifetimeAltA>(temp_tag_a),
                                                   oascpp::variant_case<LifetimeAltB>(temp_tag_b))
                    .has_value());

    // Overwrite temporaries before they go out of scope to catch any dangling string_view.
    temp_field.assign(64, '!');
    temp_disc.assign(64, '!');
    temp_tag_a.assign(64, '!');
    temp_tag_b.assign(64, '!');
    temp_a_field.assign(64, '!');
    temp_b_field.assign(64, '!');
  }

  ASSERT_TRUE(bindings.verify<LifetimeStruct>().has_value());
  ASSERT_TRUE(bindings.verify<LifetimeVariant>().has_value());

  const auto struct_doc = make_document(Json::object({{expected_field_name, "safe"}}));
  const auto struct_res = bindings.decode<LifetimeStruct>(struct_doc.root());
  ASSERT_TRUE(struct_res.has_value());
  EXPECT_EQ(struct_res.value().value, "safe");

  const auto var_a_doc =
      make_document(Json::object({{expected_disc_prop, expected_tag_a}, {std::string(64, 'x'), 42}}));
  const auto var_a_res = bindings.decode<LifetimeVariant>(var_a_doc.root());
  ASSERT_TRUE(var_a_res.has_value());
  ASSERT_TRUE(std::holds_alternative<LifetimeAltA>(var_a_res.value()));
  EXPECT_EQ(std::get<LifetimeAltA>(var_a_res.value()).a, 42);

  const auto var_b_doc =
      make_document(Json::object({{expected_disc_prop, expected_tag_b}, {std::string(64, 'y'), "ok"}}));
  const auto var_b_res = bindings.decode<LifetimeVariant>(var_b_doc.root());
  ASSERT_TRUE(var_b_res.has_value());
  ASSERT_TRUE(std::holds_alternative<LifetimeAltB>(var_b_res.value()));
  EXPECT_EQ(std::get<LifetimeAltB>(var_b_res.value()).b, "ok");
}

TEST(Oascpp, binding_decodes_filesystem_paths_and_chrono_values) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<StandardTypesHolder>(oascpp::field("config_path", &StandardTypesHolder::config_path),
                                             oascpp::field("timeout_ms", &StandardTypesHolder::timeout),
                                             oascpp::field("scale", &StandardTypesHolder::scale),
                                             oascpp::field("created_at", &StandardTypesHolder::created_at),
                                             oascpp::field("fallback_path", &StandardTypesHolder::fallback_path),
                                             oascpp::field("intervals", &StandardTypesHolder::intervals))
                  .has_value());
  ASSERT_TRUE(bindings.verify<StandardTypesHolder>().has_value());

  const auto document = make_document(Json::object({
      {"config_path", "config/runtime.json"},
      {"timeout_ms", 1500},
      {"scale", 1.25},
      {"created_at", "2024-01-02T03:04:05.123456789Z"},
      {"fallback_path", "config/fallback.json"},
      {"intervals", Json::array({2, 3})},
  }));
  const auto decoded = bindings.decode<StandardTypesHolder>(document.root());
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

  EXPECT_EQ(bindings.decode<std::chrono::milliseconds>(make_document(Json(7.0)).root()).value().count(), 7);
  EXPECT_FALSE(bindings.decode<std::chrono::milliseconds>(make_document(Json(1.5)).root()).has_value());
}

TEST(Oascpp, binding_decodes_system_clock_time_point_offsets_and_leap_seconds) {
  oascpp::Bindings bindings;
  const auto utc =
      bindings.decode<SystemClock::time_point>(make_document(Json("2024-01-02T03:04:05.123456789Z")).root());
  const auto offset =
      bindings.decode<SystemClock::time_point>(make_document(Json("2024-01-02T11:04:05.123456789+08:00")).root());
  ASSERT_TRUE(utc.has_value());
  ASSERT_TRUE(offset.has_value());
  EXPECT_EQ(utc.value(), offset.value());

  const auto before_epoch =
      bindings.decode<SystemClock::time_point>(make_document(Json("1969-12-31T23:59:59.500Z")).root());
  ASSERT_TRUE(before_epoch.has_value());
  EXPECT_EQ(before_epoch.value().time_since_epoch(),
            std::chrono::duration_cast<SystemClock::duration>(std::chrono::milliseconds(-500)));

  const auto leap_second = bindings.decode<SystemClock::time_point>(make_document(Json("2016-12-31T23:59:60Z")).root());
  const auto next_second = bindings.decode<SystemClock::time_point>(make_document(Json("2017-01-01T00:00:00Z")).root());
  ASSERT_TRUE(leap_second.has_value());
  ASSERT_TRUE(next_second.has_value());
  EXPECT_EQ(leap_second.value(), next_second.value());

  const char* const invalid_date_times[] = {
      "2024-02-30T00:00:00Z",      "2024-01-01T24:00:00Z", "2024-01-01T00:00:00",
      "2024-01-01T00:00:00+24:00", "2023-12-31T12:00:60Z", "2024-01-01T00:00:00.Z",
  };
  for (const char* const invalid : invalid_date_times) {
    const auto result = bindings.decode<SystemClock::time_point>(make_document(Json(invalid)).root());
    ASSERT_FALSE(result.has_value()) << invalid;
    EXPECT_EQ(result.diagnostics().first_error_code(), oascpp::CoreError::invalid_value) << invalid;
  }
}

TEST(Oascpp, binding_reports_standard_value_errors_at_field_paths) {
  oascpp::Bindings bindings;
  ASSERT_TRUE(bindings
                  .bind<StandardErrorHolder>(oascpp::field("path", &StandardErrorHolder::config_path),
                                             oascpp::field("timeout", &StandardErrorHolder::timeout),
                                             oascpp::field("when", &StandardErrorHolder::when))
                  .has_value());

  const auto invalid = make_document(Json::object({
      {"path", 42},
      {"timeout", "fast"},
      {"when", "not-a-date-time"},
  }));
  const auto result = bindings.decode<StandardErrorHolder>(invalid.root());
  ASSERT_FALSE(result.has_value());
  const auto& errors = result.diagnostics().errors();
  ASSERT_EQ(errors.size(), 3u);
  EXPECT_EQ(errors[0].instance_path.to_string(), "/path");
  EXPECT_EQ(errors[0].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[1].instance_path.to_string(), "/timeout");
  EXPECT_EQ(errors[1].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(errors[2].instance_path.to_string(), "/when");
  EXPECT_EQ(errors[2].code, oascpp::CoreError::invalid_value);

  std::string path_with_nul = "config";
  path_with_nul.push_back('\0');
  path_with_nul += "runtime.json";
  const auto nul_result = bindings.decode<std::filesystem::path>(make_document(Json(path_with_nul)).root());
  ASSERT_FALSE(nul_result.has_value());
  EXPECT_EQ(nul_result.diagnostics().first_error_code(), oascpp::CoreError::invalid_value);

  // Malformed UTF-8 is rejected before path construction so the result is the
  // same on POSIX and on Windows, where UTF-8 conversion may throw.
  const std::string invalid_utf8 = std::string("bad") + '\xFF' + "path";
  const auto invalid_utf8_result = bindings.decode<std::filesystem::path>(make_document(Json(invalid_utf8)).root());
  ASSERT_FALSE(invalid_utf8_result.has_value());
  EXPECT_EQ(invalid_utf8_result.diagnostics().first_error_code(), oascpp::CoreError::invalid_value);

  const std::string overlong_utf8 = "\xC0\xAF";
  const auto overlong_result = bindings.decode<std::filesystem::path>(make_document(Json(overlong_utf8)).root());
  ASSERT_FALSE(overlong_result.has_value());
  EXPECT_EQ(overlong_result.diagnostics().first_error_code(), oascpp::CoreError::invalid_value);

  const std::string surrogate_utf8 = "\xED\xA0\x80";
  const auto surrogate_result = bindings.decode<std::filesystem::path>(make_document(Json(surrogate_utf8)).root());
  ASSERT_FALSE(surrogate_result.has_value());
  EXPECT_EQ(surrogate_result.diagnostics().first_error_code(), oascpp::CoreError::invalid_value);

  // Valid multi-byte UTF-8 still decodes. Compare against explicit UTF-8 bytes:
  // std::filesystem::path(const char*) interprets narrow input as the native
  // code page on Windows, independent of the source character set.
  const std::string expected_utf8 = "\xE9\x85\x8D\xE7\xBD\xAE/\xE8\xB7\xAF\xE5\xBE\x84.json";
  const auto utf8_result = bindings.decode<std::filesystem::path>(make_document(Json(expected_utf8)).root());
  ASSERT_TRUE(utf8_result.has_value());
  EXPECT_EQ(utf8_result.value().generic_u8string(), expected_utf8);
}
