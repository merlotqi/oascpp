#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <oascpp/binding.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/regex/ecma_262.hpp>
#include <oascpp/schema/compiler.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "json_dsl.hpp"

using oascpp_test::Json;
using oascpp_test::make_document;

namespace concurrency_test {

struct Address {
  std::string city;
  int zip = 0;
};

struct Order {
  std::string order_id;
  std::string email;
  int quantity = 0;
  std::vector<std::string> tags;
  Address shipping;
  std::optional<int> priority;
};

bool operator==(const Address& lhs, const Address& rhs) { return lhs.city == rhs.city && lhs.zip == rhs.zip; }

bool operator==(const Order& lhs, const Order& rhs) {
  return lhs.order_id == rhs.order_id && lhs.email == rhs.email && lhs.quantity == rhs.quantity &&
         lhs.tags == rhs.tags && lhs.shipping == rhs.shipping && lhs.priority == rhs.priority;
}

}  // namespace concurrency_test

OASCPP_STATIC_BIND(concurrency_test::Address, oascpp::static_field("city", &concurrency_test::Address::city),
                   oascpp::static_field("zip", &concurrency_test::Address::zip));

OASCPP_STATIC_BIND(concurrency_test::Order, oascpp::static_field("orderId", &concurrency_test::Order::order_id),
                   oascpp::static_field("email", &concurrency_test::Order::email),
                   oascpp::static_field("quantity", &concurrency_test::Order::quantity),
                   oascpp::static_field("tags", &concurrency_test::Order::tags),
                   oascpp::static_field("shipping", &concurrency_test::Order::shipping),
                   oascpp::static_field("priority", &concurrency_test::Order::priority));

namespace {

using namespace concurrency_test;

namespace js = oascpp::schema;
namespace oa = oascpp::openapi;

template <class Fn>
void run_workers(unsigned workers, Fn&& fn) {
  std::vector<std::thread> threads;
  threads.reserve(workers);
  for (unsigned worker = 0; worker < workers; ++worker) {
    threads.emplace_back(fn, worker);
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
}

Json order_schema() {
  return Json::object({
      {"type", "object"},
      {"required", Json::array({"orderId", "email", "quantity", "shipping"})},
      {"properties",
       Json::object({
           {"orderId", Json::object({{"type", "string"}, {"pattern", "^ORD-[0-9]{4}$"}})},
           {"email", Json::object({{"type", "string"}, {"format", "email"}})},
           {"quantity", Json::object({{"type", "integer"}, {"minimum", 1}, {"maximum", 50}})},
           {"tags", Json::object({{"type", "array"},
                                  {"uniqueItems", true},
                                  {"items", Json::object({{"type", "string"}, {"minLength", 1}})}})},
           {"shipping",
            Json::object(
                {{"type", "object"},
                 {"required", Json::array({"city", "zip"})},
                 {"properties",
                  Json::object({{"city", Json::object({{"type", "string"}, {"minLength", 2}})},
                                {"zip", Json::object({{"type", "integer"}, {"minimum", 10000}, {"maximum", 99999}})}})},
                 {"additionalProperties", false}})},
           {"priority", Json::object({{"type", "integer"}, {"minimum", 0}, {"maximum", 9}, {"default", 3}})},
       })},
      {"additionalProperties", false},
  });
}

Json valid_order() {
  return Json::object({
      {"orderId", "ORD-1234"},
      {"email", "ada@example.com"},
      {"quantity", 2},
      {"tags", Json::array({"fast", "gift"})},
      {"shipping", Json::object({{"city", "Paris"}, {"zip", 75001}})},
  });
}

Json invalid_order_id() {
  return Json::object({
      {"orderId", "ORD-12"},
      {"email", "ada@example.com"},
      {"quantity", 2},
      {"shipping", Json::object({{"city", "Paris"}, {"zip", 75001}})},
  });
}

Json invalid_email() {
  return Json::object({
      {"orderId", "ORD-1234"},
      {"email", "ada-at-example.com"},
      {"quantity", 2},
      {"shipping", Json::object({{"city", "Paris"}, {"zip", 75001}})},
  });
}

Json invalid_quantity_type() {
  return Json::object({
      {"orderId", "ORD-1234"},
      {"email", "ada@example.com"},
      {"quantity", "two"},
      {"shipping", Json::object({{"city", "Paris"}, {"zip", 75001}})},
  });
}

oascpp::Bindings make_order_bindings() {
  oascpp::Bindings bindings;
  EXPECT_TRUE(
      bindings.bind<Address>(oascpp::field("city", &Address::city), oascpp::field("zip", &Address::zip)).has_value());
  EXPECT_TRUE(bindings
                  .bind<Order>(oascpp::field("orderId", &Order::order_id), oascpp::field("email", &Order::email),
                               oascpp::field("quantity", &Order::quantity), oascpp::field("tags", &Order::tags),
                               oascpp::field("shipping", &Order::shipping), oascpp::field("priority", &Order::priority))
                  .has_value());
  EXPECT_TRUE(bindings.verify<Order>().has_value());
  return bindings;
}

TEST(Concurrency, shared_compiled_schema_and_options_validate_concurrently) {
  const auto schema_doc = make_document(order_schema());
  const auto compiled = js::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& schema = compiled.value();
  const js::ValidationOptions options = js::make_strict_validation_options(schema);

  const auto valid_doc = make_document(valid_order());
  const auto bad_id_doc = make_document(invalid_order_id());
  const auto bad_email_doc = make_document(invalid_email());
  const auto bad_type_doc = make_document(invalid_quantity_type());
  ASSERT_TRUE(js::validate(schema, valid_doc.root(), options).ok());

  std::atomic<int> failures{0};
  constexpr unsigned kWorkers = 8;
  constexpr int kIterations = 120;
  run_workers(kWorkers, [&](unsigned worker) {
    for (int iteration = 0; iteration < kIterations; ++iteration) {
      const oascpp::ValidationResult valid = js::validate(schema, valid_doc.root(), options);
      if (!valid.ok()) {
        ++failures;
      }
      const oascpp::ValidationResult bad_id = js::validate(schema, bad_id_doc.root(), options);
      if (bad_id.ok() || bad_id.first_error_code() != js::SchemaError::string_pattern ||
          bad_id.errors().front().instance_path.to_string() != "/orderId") {
        ++failures;
      }
      const oascpp::ValidationResult bad_email = js::validate(schema, bad_email_doc.root(), options);
      if (bad_email.ok() || bad_email.first_error_code() != js::SchemaError::string_format ||
          bad_email.errors().front().instance_path.to_string() != "/email") {
        ++failures;
      }
      const oascpp::ValidationResult bad_type = js::validate(schema, bad_type_doc.root(), options);
      if (bad_type.ok() || bad_type.first_error_code() != js::SchemaError::type_mismatch ||
          bad_type.errors().front().instance_path.to_string() != "/quantity") {
        ++failures;
      }
      static_cast<void>(worker);
    }
  });
  EXPECT_EQ(failures.load(), 0);
}

TEST(Concurrency, shared_bindings_and_static_decode_with_schema_defaults_are_isolated) {
  const auto schema_doc = make_document(order_schema());
  const auto compiled = js::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& schema = compiled.value();
  const oascpp::Bindings bindings = make_order_bindings();

  const auto valid_doc = make_document(valid_order());
  const auto bad_id_doc = make_document(invalid_order_id());
  const auto bad_email_doc = make_document(invalid_email());
  const auto bad_type_doc = make_document(invalid_quantity_type());
  const js::ValidationOptions options = js::make_strict_validation_options(schema);

  Order expected;
  expected.order_id = "ORD-1234";
  expected.email = "ada@example.com";
  expected.quantity = 2;
  expected.tags = {"fast", "gift"};
  expected.shipping = Address{"Paris", 75001};
  expected.priority = 3;  // injected from the schema `default`

  std::atomic<int> failures{0};
  constexpr unsigned kWorkers = 8;
  constexpr int kIterations = 100;
  run_workers(kWorkers, [&](unsigned worker) {
    for (int iteration = 0; iteration < kIterations; ++iteration) {
      const auto runtime = bindings.decode<Order>(valid_doc.root(), schema, schema.root());
      const auto compiled_static = oascpp::decode<Order>(valid_doc.root(), schema, schema.root());
      if (!runtime.has_value() || !compiled_static.has_value() || !(*runtime == *compiled_static) ||
          !(*runtime == expected)) {
        ++failures;
        continue;
      }
      // Binding-level failure (the schema would also reject it, but decode is
      // called without a validation pass here): the diagnostic path must stay
      // thread-local.
      const auto rejected_runtime = bindings.decode<Order>(bad_type_doc.root(), schema, schema.root());
      const auto rejected_static = oascpp::decode<Order>(bad_type_doc.root(), schema, schema.root());
      if (rejected_runtime.has_value() || rejected_static.has_value() ||
          rejected_runtime.error().first_error_code() != js::SchemaError::type_mismatch ||
          rejected_static.error().first_error_code() != js::SchemaError::type_mismatch ||
          rejected_runtime.error().errors().front().instance_path.to_string() != "/quantity" ||
          rejected_static.error().errors().front().instance_path.to_string() != "/quantity") {
        ++failures;
      }
      const oascpp::ValidationResult bad_id = js::validate(schema, bad_id_doc.root(), options);
      if (bad_id.ok() || bad_id.first_error_code() != js::SchemaError::string_pattern ||
          bad_id.errors().front().instance_path.to_string() != "/orderId") {
        ++failures;
      }
      const oascpp::ValidationResult bad_email = js::validate(schema, bad_email_doc.root(), options);
      if (bad_email.ok() || bad_email.first_error_code() != js::SchemaError::string_format ||
          bad_email.errors().front().instance_path.to_string() != "/email") {
        ++failures;
      }
      static_cast<void>(worker);
    }
  });
  EXPECT_EQ(failures.load(), 0);
}

TEST(Concurrency, shared_openapi_document_target_decodes_concurrently) {
  const auto openapi_doc = make_document(Json::object({
      {"openapi", "3.1.0"},
      {"info", Json::object({{"title", "Concurrent API"}, {"version", "1.0.0"}})},
      {"paths",
       Json::object(
           {{"/orders",
             Json::object(
                 {{"post",
                   Json::object(
                       {{"operationId", "submitOrder"},
                        {"requestBody",
                         Json::object(
                             {{"required", true},
                              {"content",
                               Json::object(
                                   {{"application/json",
                                     Json::object(
                                         {{"schema", Json::object({{"$ref", "#/components/schemas/Order"}})}})}})}})},
                        {"responses", Json::object({{"200", Json::object({{"description", "ok"}})}})}})}})}})},
      {"components", Json::object({{"schemas", Json::object({{"Order", order_schema()}})}})},
  }));
  oa::CompileOptions compile_options;
  compile_options.validation_options = js::make_strict_validation_options();
  auto api = oa::Document::compile(openapi_doc, std::move(compile_options));
  ASSERT_TRUE(api.has_value()) << api.error().message;
  auto operation = api->operation("submitOrder");
  ASSERT_TRUE(operation.has_value()) << operation.error().message;
  auto target_result = operation->request_body("application/json");
  ASSERT_TRUE(target_result.has_value()) << target_result.error().message;
  const oa::Target target = *target_result;
  const oascpp::Bindings bindings = make_order_bindings();

  const auto valid_doc = make_document(valid_order());
  const auto bad_id_doc = make_document(invalid_order_id());
  const auto bad_email_doc = make_document(invalid_email());

  const auto reference = target.decode<Order>(valid_doc.root());
  ASSERT_TRUE(reference.has_value()) << reference.error().summary();
  ASSERT_EQ(reference.value().priority, 3);

  std::atomic<int> failures{0};
  constexpr unsigned kWorkers = 8;
  constexpr int kIterations = 80;
  run_workers(kWorkers, [&](unsigned worker) {
    for (int iteration = 0; iteration < kIterations; ++iteration) {
      const auto static_decoded = target.decode<Order>(valid_doc.root());
      const auto runtime_decoded = target.decode<Order>(valid_doc.root(), bindings);
      if (!static_decoded.has_value() || !runtime_decoded.has_value() || !(*static_decoded == reference.value()) ||
          !(*runtime_decoded == reference.value())) {
        ++failures;
      }
      const auto rejected = target.decode<Order>(bad_id_doc.root(), bindings);
      if (rejected.has_value() || rejected.error().first_error_code() != js::SchemaError::string_pattern ||
          rejected.error().errors().front().instance_path.to_string() != "/orderId") {
        ++failures;
      }
      const auto rejected_email = target.decode<Order>(bad_email_doc.root());
      if (rejected_email.has_value() || rejected_email.error().first_error_code() != js::SchemaError::string_format ||
          rejected_email.error().errors().front().instance_path.to_string() != "/email") {
        ++failures;
      }
      static_cast<void>(worker);
    }
  });
  EXPECT_EQ(failures.load(), 0);
}

TEST(Concurrency, shared_compiled_regex_table_matches_concurrently) {
  const oascpp::regex::CompiledEcma262Table table(
      std::vector<std::string_view>{"^[a-z]+$", "^SKU-[A-Z0-9]{4}$", "\\p{L}+", "^[0-9]{5}$"});

  std::atomic<int> failures{0};
  constexpr unsigned kWorkers = 8;
  constexpr int kIterations = 300;
  run_workers(kWorkers, [&](unsigned worker) {
    for (int iteration = 0; iteration < kIterations; ++iteration) {
      if (!table.match("^[a-z]+$", "abcdef") || table.match("^[a-z]+$", "abc1")) {
        ++failures;
      }
      if (!table.match("^SKU-[A-Z0-9]{4}$", "SKU-A1B2") || table.match("^SKU-[A-Z0-9]{4}$", "SKU-A1B")) {
        ++failures;
      }
      if (!table.match("\\p{L}+", "h\xC3\xA9llo") || table.match("\\p{L}+", "12345")) {
        ++failures;
      }
      if (!table.match("^[0-9]{5}$", "75001") || table.match("^[0-9]{5}$", "7500")) {
        ++failures;
      }
      static_cast<void>(worker);
    }
  });
  EXPECT_EQ(failures.load(), 0);
}

TEST(Concurrency, high_concurrency_mixed_workload_matches_reference) {
  const auto schema_doc = make_document(order_schema());
  const auto compiled = js::compile_schema(schema_doc);
  ASSERT_TRUE(compiled.has_value()) << compiled.error().message;
  const js::CompiledSchema& schema = compiled.value();
  const oascpp::Bindings bindings = make_order_bindings();

  const auto valid_doc = make_document(valid_order());
  const auto bad_id_doc = make_document(invalid_order_id());
  const auto bad_email_doc = make_document(invalid_email());
  const auto bad_type_doc = make_document(invalid_quantity_type());

  const auto reference = bindings.decode<Order>(valid_doc.root(), schema, schema.root());
  ASSERT_TRUE(reference.has_value()) << reference.error().summary();
  const js::ValidationOptions options = js::make_strict_validation_options(schema);

  const unsigned hardware = std::thread::hardware_concurrency();
  const unsigned workers = std::min(32u, std::max(8u, hardware * 2u));
  constexpr int kIterations = 40;

  std::atomic<std::size_t> rounds{0};
  std::atomic<int> failures{0};
  run_workers(workers, [&](unsigned worker) {
    for (int iteration = 0; iteration < kIterations; ++iteration) {
      // Rotate the starting document per worker so threads interleave on the
      // shared fixtures instead of all hitting the same one in lockstep.
      for (std::size_t step = 0; step < 4; ++step) {
        const std::size_t index = (step + worker + static_cast<std::size_t>(iteration)) % 4;
        if (index == 0) {
          const auto runtime = bindings.decode<Order>(valid_doc.root(), schema, schema.root());
          const auto compiled_static = oascpp::decode<Order>(valid_doc.root(), schema, schema.root());
          const oascpp::ValidationResult validation = js::validate(schema, valid_doc.root(), options);
          if (!runtime.has_value() || !compiled_static.has_value() || !(*runtime == reference.value()) ||
              !(*compiled_static == reference.value()) || !validation.ok()) {
            ++failures;
          }
        } else if (index == 3) {
          const auto rejected = bindings.decode<Order>(bad_type_doc.root(), schema, schema.root());
          if (rejected.has_value() || rejected.error().first_error_code() != js::SchemaError::type_mismatch ||
              rejected.error().errors().front().instance_path.to_string() != "/quantity") {
            ++failures;
          }
        } else {
          const auto& invalid_doc = index == 1 ? bad_id_doc : bad_email_doc;
          const js::SchemaError expected_code =
              index == 1 ? js::SchemaError::string_pattern : js::SchemaError::string_format;
          const char* const expected_path = index == 1 ? "/orderId" : "/email";
          const oascpp::ValidationResult rejected = js::validate(schema, invalid_doc.root(), options);
          if (rejected.ok() || rejected.first_error_code() != expected_code ||
              rejected.errors().front().instance_path.to_string() != expected_path) {
            ++failures;
          }
        }
        rounds.fetch_add(1, std::memory_order_relaxed);
      }
    }
  });
  EXPECT_EQ(failures.load(), 0);
  EXPECT_EQ(rounds.load(), static_cast<std::size_t>(workers) * kIterations * 4);
}

}  // namespace
