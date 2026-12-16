// Thread-scaling benchmarks for the read-only hot paths: schema validation,
// compile-time and runtime binding decode, OpenAPI target decode, and direct
// compiled-regex matching. Every fixture is built once and then shared by all
// threads, which is the intended deployment model for oascpp.
//
// Rows are registered for 1, 2, 4, and 8 threads. Google Benchmark reports
// per-iteration wall time and items/s; compare items/s across the thread
// counts to see how the shared fixtures scale.

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <oascpp/binding.hpp>
#include <oascpp/document_builder.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/regex/ecma_262.hpp>
#include <oascpp/schema/pattern.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using oascpp::DocumentBuilder;

enum class BenchTier {
  standard,
  gold,
  platinum,
};

struct BenchItem {
  std::string sku;
  int qty = 0;
};

struct BenchAddress {
  std::string country;
  std::string postal;
};

struct BenchOrder {
  int id = 0;
  std::string name;
  std::string email;
  int quantity = 0;
  double price = 0.0;
  bool active = false;
  BenchTier tier = BenchTier::standard;
  std::vector<std::string> tags;
  std::vector<BenchItem> items;
  BenchAddress address;
};

}  // namespace

OASCPP_STATIC_ENUM(BenchTier, oascpp::enum_entry<BenchTier>("standard", BenchTier::standard),
                   oascpp::enum_entry<BenchTier>("gold", BenchTier::gold),
                   oascpp::enum_entry<BenchTier>("platinum", BenchTier::platinum));

OASCPP_STATIC_BIND(BenchItem, oascpp::static_field("sku", &BenchItem::sku),
                   oascpp::static_field("qty", &BenchItem::qty));

OASCPP_STATIC_BIND(BenchAddress, oascpp::static_field("country", &BenchAddress::country),
                   oascpp::static_field("postal", &BenchAddress::postal));

OASCPP_STATIC_BIND(BenchOrder, oascpp::static_field("id", &BenchOrder::id),
                   oascpp::static_field("name", &BenchOrder::name), oascpp::static_field("email", &BenchOrder::email),
                   oascpp::static_field("quantity", &BenchOrder::quantity),
                   oascpp::static_field("price", &BenchOrder::price),
                   oascpp::static_field("active", &BenchOrder::active), oascpp::static_field("tier", &BenchOrder::tier),
                   oascpp::static_field("tags", &BenchOrder::tags), oascpp::static_field("items", &BenchOrder::items),
                   oascpp::static_field("address", &BenchOrder::address));

namespace {

void require(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "Benchmark setup check failed: %s\n", what);
    std::exit(1);
  }
}

DocumentBuilder::NodeId add_type(DocumentBuilder& b, std::string_view type_name) {
  const auto node = b.make_object();
  b.append_member(node, "type", b.make_string(type_name));
  return node;
}

DocumentBuilder::NodeId add_string_property(DocumentBuilder& b, std::string_view type_name, std::string_view keyword,
                                            std::string_view value) {
  const auto node = add_type(b, type_name);
  b.append_member(node, keyword, b.make_string(value));
  return node;
}

DocumentBuilder::NodeId add_string_array(DocumentBuilder& b, std::initializer_list<std::string_view> values) {
  const auto array = b.make_array();
  for (const std::string_view value : values) {
    b.append(array, b.make_string(value));
  }
  return array;
}

oascpp::ParsedDocument build_order_schema_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "type", b.make_string("object"));
  const auto props = b.make_object();

  const auto id = add_type(b, "integer");
  b.append_member(id, "minimum", b.make_integer(1));
  b.append_member(props, "id", id);

  const auto name = add_type(b, "string");
  b.append_member(name, "minLength", b.make_integer(2));
  b.append_member(name, "maxLength", b.make_integer(60));
  b.append_member(props, "name", name);

  const auto email = add_type(b, "string");
  b.append_member(email, "format", b.make_string("email"));
  b.append_member(props, "email", email);

  const auto quantity = add_type(b, "integer");
  b.append_member(quantity, "minimum", b.make_integer(1));
  b.append_member(quantity, "maximum", b.make_integer(99));
  b.append_member(props, "quantity", quantity);

  const auto price = add_type(b, "number");
  b.append_member(price, "minimum", b.make_integer(0));
  b.append_member(props, "price", price);

  b.append_member(props, "active", add_type(b, "boolean"));

  const auto tier = add_type(b, "string");
  b.append_member(tier, "enum", add_string_array(b, {"standard", "gold", "platinum"}));
  b.append_member(tier, "default", b.make_string("standard"));
  b.append_member(props, "tier", tier);

  const auto tags = add_type(b, "array");
  b.append_member(tags, "minItems", b.make_integer(1));
  b.append_member(tags, "maxItems", b.make_integer(5));
  b.append_member(tags, "uniqueItems", b.make_boolean(true));
  const auto tag_item = add_type(b, "string");
  b.append_member(tag_item, "minLength", b.make_integer(1));
  b.append_member(tags, "items", tag_item);
  b.append_member(props, "tags", tags);

  const auto item = b.make_object();
  b.append_member(item, "type", b.make_string("object"));
  const auto item_props = b.make_object();
  b.append_member(item_props, "sku", add_string_property(b, "string", "pattern", "^SKU-[A-Z0-9]{4}$"));
  const auto item_qty = add_type(b, "integer");
  b.append_member(item_qty, "minimum", b.make_integer(1));
  b.append_member(item_qty, "maximum", b.make_integer(99));
  b.append_member(item_props, "qty", item_qty);
  b.append_member(item, "properties", item_props);
  b.append_member(item, "required", add_string_array(b, {"sku", "qty"}));
  b.append_member(item, "additionalProperties", b.make_boolean(false));

  const auto items = add_type(b, "array");
  b.append_member(items, "minItems", b.make_integer(1));
  b.append_member(items, "items", item);
  b.append_member(props, "items", items);

  const auto address = b.make_object();
  b.append_member(address, "type", b.make_string("object"));
  const auto address_props = b.make_object();
  b.append_member(address_props, "country", add_string_property(b, "string", "pattern", "^[A-Z]{2}$"));
  b.append_member(address_props, "postal", add_string_property(b, "string", "pattern", "^[0-9]{5}$"));
  b.append_member(address, "properties", address_props);
  b.append_member(address, "required", add_string_array(b, {"country", "postal"}));
  b.append_member(address, "additionalProperties", b.make_boolean(false));
  b.append_member(props, "address", address);

  b.append_member(root, "properties", props);
  b.append_member(
      root, "required",
      add_string_array(b, {"id", "name", "email", "quantity", "price", "active", "tags", "items", "address"}));
  b.append_member(root, "additionalProperties", b.make_boolean(false));
  return b.finish();
}

oascpp::ParsedDocument build_order_instance_doc(bool valid) {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "id", b.make_integer(42));
  b.append_member(root, "name", b.make_string("Ada Lovelace"));
  b.append_member(root, "email", b.make_string(valid ? "ada@example.com" : "ada-at-example.com"));
  b.append_member(root, "quantity", b.make_integer(3));
  b.append_member(root, "price", b.make_real(19.5));
  b.append_member(root, "active", b.make_boolean(true));
  b.append_member(root, "tier", b.make_string("gold"));
  b.append_member(root, "tags", add_string_array(b, {"fast", "hot-path"}));

  const auto items = b.make_array();
  for (int index = 0; index < 2; ++index) {
    const auto item = b.make_object();
    b.append_member(item, "sku", b.make_string(index == 0 ? "SKU-A1B2" : "SKU-C3D4"));
    b.append_member(item, "qty", b.make_integer(index + 1));
    b.append(items, item);
  }
  b.append_member(root, "items", items);

  const auto address = b.make_object();
  b.append_member(address, "country", b.make_string("US"));
  b.append_member(address, "postal", b.make_string("94043"));
  b.append_member(root, "address", address);
  return b.finish();
}

oascpp::ParsedDocument build_openapi_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "openapi", b.make_string("3.1.0"));
  const auto info = b.make_object();
  b.append_member(info, "title", b.make_string("Concurrent Bench API"));
  b.append_member(info, "version", b.make_string("1.0.0"));
  b.append_member(root, "info", info);

  const auto paths = b.make_object();
  const auto orders_path = b.make_object();
  const auto post_op = b.make_object();
  b.append_member(post_op, "operationId", b.make_string("submitOrder"));
  const auto request_body = b.make_object();
  b.append_member(request_body, "required", b.make_boolean(true));
  const auto content = b.make_object();
  const auto app_json = b.make_object();
  const auto body_schema = b.make_object();
  b.append_member(body_schema, "$ref", b.make_string("#/components/schemas/BenchOrder"));
  b.append_member(app_json, "schema", body_schema);
  b.append_member(content, "application/json", app_json);
  b.append_member(request_body, "content", content);
  b.append_member(post_op, "requestBody", request_body);
  const auto responses = b.make_object();
  const auto response = b.make_object();
  b.append_member(response, "description", b.make_string("ok"));
  b.append_member(responses, "200", response);
  b.append_member(post_op, "responses", responses);
  b.append_member(orders_path, "post", post_op);
  b.append_member(paths, "/orders", orders_path);
  b.append_member(root, "paths", paths);

  const auto components = b.make_object();
  const auto schemas = b.make_object();
  const auto order_schema = b.make_object();
  b.append_member(order_schema, "type", b.make_string("object"));
  const auto order_props = b.make_object();
  b.append_member(order_props, "id", add_type(b, "integer"));
  b.append_member(order_props, "name", add_type(b, "string"));
  b.append_member(order_props, "email", add_type(b, "string"));
  b.append_member(order_props, "quantity", add_type(b, "integer"));
  b.append_member(order_props, "price", add_type(b, "number"));
  b.append_member(order_props, "active", add_type(b, "boolean"));
  const auto tier = add_type(b, "string");
  b.append_member(tier, "enum", add_string_array(b, {"standard", "gold", "platinum"}));
  b.append_member(tier, "default", b.make_string("standard"));
  b.append_member(order_props, "tier", tier);
  const auto tags = add_type(b, "array");
  b.append_member(tags, "items", add_type(b, "string"));
  b.append_member(order_props, "tags", tags);
  const auto items = add_type(b, "array");
  const auto item = b.make_object();
  b.append_member(item, "type", b.make_string("object"));
  const auto item_props = b.make_object();
  b.append_member(item_props, "sku", add_type(b, "string"));
  b.append_member(item_props, "qty", add_type(b, "integer"));
  b.append_member(item, "properties", item_props);
  b.append_member(items, "items", item);
  b.append_member(order_props, "items", items);
  const auto address = b.make_object();
  b.append_member(address, "type", b.make_string("object"));
  const auto address_props = b.make_object();
  b.append_member(address_props, "country", add_type(b, "string"));
  b.append_member(address_props, "postal", add_type(b, "string"));
  b.append_member(address, "properties", address_props);
  b.append_member(order_props, "address", address);
  b.append_member(order_schema, "properties", order_props);
  b.append_member(schemas, "BenchOrder", order_schema);
  b.append_member(components, "schemas", schemas);
  b.append_member(root, "components", components);
  return b.finish();
}

struct ConcurrentFixtures {
  oascpp::schema::Schema schema;
  oascpp::ParsedDocument valid_instance;
  oascpp::ParsedDocument invalid_instance;
  oascpp::schema::ValidationOptions strict_options;
  oascpp::Bindings bindings;
  oascpp::openapi::Document api;
  oascpp::openapi::Target order_target;
  oascpp::regex::CompiledEcma262Table regex_table;

  ConcurrentFixtures() : regex_table(std::vector<std::string_view>{"^SKU-[A-Z0-9]{4}$", "^[A-Z]{2}$", "^[0-9]{5}$"}) {
    auto schema_res = oascpp::schema::Schema::compile(build_order_schema_doc());
    require(schema_res.has_value(), "compile order schema");
    schema = std::move(schema_res).value();
    strict_options = oascpp::schema::make_strict_validation_options(schema.compiled());
    valid_instance = build_order_instance_doc(true);
    invalid_instance = build_order_instance_doc(false);
    require(schema.validate(valid_instance.root(), strict_options).ok(), "validate valid order instance");
    require(!schema.validate(invalid_instance.root(), strict_options).ok(), "reject invalid order instance");

    require(bindings
                .bind_enum<BenchTier>(
                    {{"standard", BenchTier::standard}, {"gold", BenchTier::gold}, {"platinum", BenchTier::platinum}})
                .has_value(),
            "bind BenchTier");
    require(bindings.bind<BenchItem>(oascpp::field("sku", &BenchItem::sku), oascpp::field("qty", &BenchItem::qty))
                .has_value(),
            "bind BenchItem");
    require(bindings
                .bind<BenchAddress>(oascpp::field("country", &BenchAddress::country),
                                    oascpp::field("postal", &BenchAddress::postal))
                .has_value(),
            "bind BenchAddress");
    require(bindings
                .bind<BenchOrder>(
                    oascpp::field("id", &BenchOrder::id), oascpp::field("name", &BenchOrder::name),
                    oascpp::field("email", &BenchOrder::email), oascpp::field("quantity", &BenchOrder::quantity),
                    oascpp::field("price", &BenchOrder::price), oascpp::field("active", &BenchOrder::active),
                    oascpp::field("tier", &BenchOrder::tier), oascpp::field("tags", &BenchOrder::tags),
                    oascpp::field("items", &BenchOrder::items), oascpp::field("address", &BenchOrder::address))
                .has_value(),
            "bind BenchOrder");
    require(bindings.verify<BenchOrder>().has_value(), "verify BenchOrder");
    require(bindings.decode<BenchOrder>(valid_instance.root(), schema.compiled(), schema.compiled().root()).has_value(),
            "runtime decode valid order instance");
    require(oascpp::decode<BenchOrder>(valid_instance.root(), schema.compiled(), schema.compiled().root()).has_value(),
            "static decode valid order instance");

    auto api_res = oascpp::openapi::Document::compile(build_openapi_doc());
    require(api_res.has_value(), "compile OpenAPI document");
    api = std::move(api_res).value();
    auto op_res = api.operation("submitOrder");
    require(op_res.has_value(), "resolve submitOrder operation");
    auto target_res = op_res->request_body("application/json");
    require(target_res.has_value(), "resolve submitOrder request body");
    order_target = target_res.value();
    require(order_target.decode<BenchOrder>(valid_instance.root()).has_value(), "OpenAPI target decode");
  }
};

const ConcurrentFixtures& fixtures() {
  static const ConcurrentFixtures instance;
  return instance;
}

constexpr std::string_view kSkuPattern = "^SKU-[A-Z0-9]{4}$";

void BM_ConcurrentValidateValid(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.valid_instance.root();
  for (auto _ : state) {
    auto result = oascpp::schema::validate(f.schema.compiled(), root, f.strict_options);
    benchmark::DoNotOptimize(result);
  }
}

void BM_ConcurrentValidateInvalid(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.invalid_instance.root();
  for (auto _ : state) {
    auto result = oascpp::schema::validate(f.schema.compiled(), root, f.strict_options);
    benchmark::DoNotOptimize(result);
  }
}

void BM_ConcurrentDecodeStatic(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.valid_instance.root();
  for (auto _ : state) {
    auto decoded = oascpp::decode<BenchOrder>(root, f.schema.compiled(), f.schema.compiled().root());
    benchmark::DoNotOptimize(decoded);
  }
}

void BM_ConcurrentDecodeRuntime(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.valid_instance.root();
  for (auto _ : state) {
    auto decoded = f.bindings.decode<BenchOrder>(root, f.schema.compiled(), f.schema.compiled().root());
    benchmark::DoNotOptimize(decoded);
  }
}

void BM_ConcurrentOpenApiDecode(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.valid_instance.root();
  for (auto _ : state) {
    auto decoded = f.order_target.decode<BenchOrder>(root);
    benchmark::DoNotOptimize(decoded);
  }
}

void BM_ConcurrentPatternMatch(benchmark::State& state) {
  const auto& f = fixtures();
  for (auto _ : state) {
    bool matched = f.regex_table.match(kSkuPattern, "SKU-A1B2");
    benchmark::DoNotOptimize(matched);
  }
}

struct ConcurrentRegistrar {
  ConcurrentRegistrar() {
    for (int threads : {1, 2, 4, 8}) {
      benchmark::RegisterBenchmark("BM_ConcurrentValidateValid", BM_ConcurrentValidateValid)
          ->Threads(threads)
          ->Arg(threads);
      benchmark::RegisterBenchmark("BM_ConcurrentValidateInvalid", BM_ConcurrentValidateInvalid)
          ->Threads(threads)
          ->Arg(threads);
      benchmark::RegisterBenchmark("BM_ConcurrentDecodeStatic", BM_ConcurrentDecodeStatic)
          ->Threads(threads)
          ->Arg(threads);
      benchmark::RegisterBenchmark("BM_ConcurrentDecodeRuntime", BM_ConcurrentDecodeRuntime)
          ->Threads(threads)
          ->Arg(threads);
      benchmark::RegisterBenchmark("BM_ConcurrentOpenApiDecode", BM_ConcurrentOpenApiDecode)
          ->Threads(threads)
          ->Arg(threads);
      benchmark::RegisterBenchmark("BM_ConcurrentPatternMatch", BM_ConcurrentPatternMatch)
          ->Threads(threads)
          ->Arg(threads);
    }
  }
};

const ConcurrentRegistrar g_concurrent_registrar;

}  // namespace
