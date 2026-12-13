#include <benchmark/benchmark.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <oascpp/binding.hpp>
#include <oascpp/document_builder.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <string_view>

namespace {

std::atomic<bool> g_counting_allocs{false};
std::atomic<std::uint64_t> g_alloc_count{0};
std::atomic<std::uint64_t> g_alloc_bytes{0};

}  // namespace

void* operator new(std::size_t size) {
  if (g_counting_allocs.load(std::memory_order_relaxed)) {
    g_alloc_count.fetch_add(1, std::memory_order_relaxed);
    g_alloc_bytes.fetch_add(static_cast<std::uint64_t>(size), std::memory_order_relaxed);
  }
  void* ptr = std::malloc(size == 0 ? 1 : size);
  if (ptr == nullptr) {
    throw std::bad_alloc();
  }
  return ptr;
}

void operator delete(void* ptr) noexcept { std::free(ptr); }

void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }

namespace {

struct BenchAddress {
  int zip = 0;
  int building = 0;
};

struct BenchUser {
  int id = 0;
  bool active = false;
  double score = 0.0;
  BenchAddress address;
};

}  // namespace

OASCPP_STATIC_BIND(BenchAddress, oascpp::static_field("zip", &BenchAddress::zip),
                   oascpp::static_field("building", &BenchAddress::building));

OASCPP_STATIC_BIND(BenchUser, oascpp::static_field("id", &BenchUser::id),
                   oascpp::static_field("active", &BenchUser::active), oascpp::static_field("score", &BenchUser::score),
                   oascpp::static_field("address", &BenchUser::address));

namespace {

using oascpp::DocumentBuilder;

DocumentBuilder::NodeId add_type_schema(DocumentBuilder& b, std::string_view type_name) {
  const auto obj = b.make_object();
  b.append_member(obj, "type", b.make_string(type_name));
  return obj;
}

oascpp::ParsedDocument build_small_user_schema_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "type", b.make_string("object"));

  const auto props = b.make_object();
  const auto id_schema = add_type_schema(b, "integer");
  b.append_member(id_schema, "minimum", b.make_integer(1));
  b.append_member(props, "id", id_schema);

  const auto age_schema = add_type_schema(b, "integer");
  b.append_member(age_schema, "minimum", b.make_integer(0));
  b.append_member(age_schema, "maximum", b.make_integer(150));
  b.append_member(props, "age", age_schema);

  b.append_member(props, "active", add_type_schema(b, "boolean"));
  b.append_member(props, "score", add_type_schema(b, "number"));
  b.append_member(root, "properties", props);

  const auto required = b.make_array();
  b.append(required, b.make_string("id"));
  b.append(required, b.make_string("age"));
  b.append(required, b.make_string("active"));
  b.append(required, b.make_string("score"));
  b.append_member(root, "required", required);
  b.append_member(root, "additionalProperties", b.make_boolean(false));
  return b.finish();
}

oascpp::ParsedDocument build_small_user_instance_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "id", b.make_integer(42));
  b.append_member(root, "age", b.make_integer(31));
  b.append_member(root, "active", b.make_boolean(true));
  b.append_member(root, "score", b.make_real(98.5));
  return b.finish();
}

oascpp::ParsedDocument build_32_props_schema_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "type", b.make_string("object"));

  const auto props = b.make_object();
  const auto required = b.make_array();
  for (int i = 0; i < 32; ++i) {
    char name_buf[16];
    std::snprintf(name_buf, sizeof(name_buf), "prop_%02d", i);
    const std::string_view name(name_buf);

    DocumentBuilder::NodeId prop_schema = DocumentBuilder::invalid_node;
    switch (i % 4) {
      case 0:
        prop_schema = add_type_schema(b, "integer");
        b.append_member(prop_schema, "minimum", b.make_integer(0));
        break;
      case 1:
        prop_schema = add_type_schema(b, "number");
        break;
      case 2:
        prop_schema = add_type_schema(b, "boolean");
        break;
      default:
        prop_schema = add_type_schema(b, "string");
        b.append_member(prop_schema, "minLength", b.make_integer(1));
        break;
    }
    b.append_member(props, name, prop_schema);
    b.append(required, b.make_string(name));
  }
  b.append_member(root, "properties", props);
  b.append_member(root, "required", required);
  b.append_member(root, "additionalProperties", b.make_boolean(false));
  return b.finish();
}

oascpp::ParsedDocument build_32_props_instance_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  for (int i = 0; i < 32; ++i) {
    char name_buf[16];
    std::snprintf(name_buf, sizeof(name_buf), "prop_%02d", i);
    const std::string_view name(name_buf);

    switch (i % 4) {
      case 0:
        b.append_member(root, name, b.make_integer(i * 10));
        break;
      case 1:
        b.append_member(root, name, b.make_real(static_cast<double>(i) + 0.25));
        break;
      case 2:
        b.append_member(root, name, b.make_boolean((i & 1) == 0));
        break;
      default:
        b.append_member(root, name, b.make_string("val"));
        break;
    }
  }
  return b.finish();
}

oascpp::ParsedDocument build_bench_user_instance_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "id", b.make_integer(1001));
  b.append_member(root, "active", b.make_boolean(true));
  b.append_member(root, "score", b.make_real(42.75));

  const auto addr = b.make_object();
  b.append_member(addr, "zip", b.make_integer(94043));
  b.append_member(addr, "building", b.make_integer(1600));
  b.append_member(root, "address", addr);
  return b.finish();
}

oascpp::ParsedDocument build_openapi_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "openapi", b.make_string("3.1.0"));

  const auto info = b.make_object();
  b.append_member(info, "title", b.make_string("Bench API"));
  b.append_member(info, "version", b.make_string("1.0.0"));
  b.append_member(root, "info", info);

  const auto paths = b.make_object();
  const auto users_path = b.make_object();
  const auto post_op = b.make_object();
  b.append_member(post_op, "operationId", b.make_string("createUser"));

  const auto req_body = b.make_object();
  b.append_member(req_body, "required", b.make_boolean(true));
  const auto content = b.make_object();
  const auto app_json = b.make_object();
  const auto body_schema_ref = b.make_object();
  b.append_member(body_schema_ref, "$ref", b.make_string("#/components/schemas/BenchUser"));
  b.append_member(app_json, "schema", body_schema_ref);
  b.append_member(content, "application/json", app_json);
  b.append_member(req_body, "content", content);
  b.append_member(post_op, "requestBody", req_body);

  const auto responses = b.make_object();
  const auto resp_200 = b.make_object();
  b.append_member(resp_200, "description", b.make_string("ok"));
  b.append_member(responses, "200", resp_200);
  b.append_member(post_op, "responses", responses);

  b.append_member(users_path, "post", post_op);
  b.append_member(paths, "/users", users_path);
  b.append_member(root, "paths", paths);

  const auto components = b.make_object();
  const auto schemas = b.make_object();

  // BenchAddress schema
  const auto addr_schema = b.make_object();
  b.append_member(addr_schema, "type", b.make_string("object"));
  const auto addr_props = b.make_object();
  b.append_member(addr_props, "zip", add_type_schema(b, "integer"));
  b.append_member(addr_props, "building", add_type_schema(b, "integer"));
  b.append_member(addr_schema, "properties", addr_props);
  const auto addr_req = b.make_array();
  b.append(addr_req, b.make_string("zip"));
  b.append(addr_req, b.make_string("building"));
  b.append_member(addr_schema, "required", addr_req);
  b.append_member(addr_schema, "additionalProperties", b.make_boolean(false));
  b.append_member(schemas, "BenchAddress", addr_schema);

  // BenchUser schema
  const auto user_schema = b.make_object();
  b.append_member(user_schema, "type", b.make_string("object"));
  const auto user_props = b.make_object();
  b.append_member(user_props, "id", add_type_schema(b, "integer"));
  b.append_member(user_props, "active", add_type_schema(b, "boolean"));
  b.append_member(user_props, "score", add_type_schema(b, "number"));
  const auto addr_ref = b.make_object();
  b.append_member(addr_ref, "$ref", b.make_string("#/components/schemas/BenchAddress"));
  b.append_member(user_props, "address", addr_ref);
  b.append_member(user_schema, "properties", user_props);
  const auto user_req = b.make_array();
  b.append(user_req, b.make_string("id"));
  b.append(user_req, b.make_string("active"));
  b.append(user_req, b.make_string("score"));
  b.append(user_req, b.make_string("address"));
  b.append_member(user_schema, "required", user_req);
  b.append_member(user_schema, "additionalProperties", b.make_boolean(false));
  b.append_member(schemas, "BenchUser", user_schema);

  b.append_member(components, "schemas", schemas);
  b.append_member(root, "components", components);
  return b.finish();
}

struct AllocScope {
  explicit AllocScope(benchmark::State& state) : state_(state) {
    g_alloc_count.store(0, std::memory_order_relaxed);
    g_alloc_bytes.store(0, std::memory_order_relaxed);
    g_counting_allocs.store(true, std::memory_order_relaxed);
  }
  ~AllocScope() {
    g_counting_allocs.store(false, std::memory_order_relaxed);
    const double iters = state_.iterations() > 0 ? static_cast<double>(state_.iterations()) : 1.0;
    state_.counters["allocs/op"] = static_cast<double>(g_alloc_count.load(std::memory_order_relaxed)) / iters;
    state_.counters["bytes/op"] = static_cast<double>(g_alloc_bytes.load(std::memory_order_relaxed)) / iters;
  }
  benchmark::State& state_;
};

void require(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "Benchmark setup check failed: %s\n", what);
    std::exit(1);
  }
}

oascpp::ParsedDocument build_pattern_schema_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "type", b.make_string("object"));

  const auto props = b.make_object();
  const auto code = add_type_schema(b, "string");
  b.append_member(code, "pattern", b.make_string("^[A-Z]{3}-[0-9]{4}$"));
  b.append_member(props, "code", code);

  const auto slug = add_type_schema(b, "string");
  b.append_member(slug, "pattern", b.make_string("^[a-z0-9]+(?:-[a-z0-9]+)*$"));
  b.append_member(props, "slug", slug);

  const auto phone = add_type_schema(b, "string");
  b.append_member(phone, "pattern", b.make_string("^\\+[1-9][0-9]{7,14}$"));
  b.append_member(props, "phone", phone);

  b.append_member(root, "properties", props);
  const auto required = b.make_array();
  b.append(required, b.make_string("code"));
  b.append(required, b.make_string("slug"));
  b.append(required, b.make_string("phone"));
  b.append_member(root, "required", required);
  b.append_member(root, "additionalProperties", b.make_boolean(false));
  return b.finish();
}

oascpp::ParsedDocument build_pattern_instance_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "code", b.make_string("ORD-2026"));
  b.append_member(root, "slug", b.make_string("fast-hot-path-v1"));
  b.append_member(root, "phone", b.make_string("+14155550199"));
  return b.finish();
}

struct BenchFixtures {
  oascpp::schema::Schema small_schema;
  oascpp::ParsedDocument small_instance;
  oascpp::schema::Schema wide_schema;
  oascpp::ParsedDocument wide_instance;
  oascpp::schema::Schema pattern_schema;
  oascpp::ParsedDocument pattern_instance;
  oascpp::schema::ValidationOptions pattern_uncompiled_opts;
  oascpp::schema::ValidationOptions pattern_precompiled_opts;
  oascpp::ParsedDocument user_instance;
  oascpp::Bindings bindings;
  oascpp::openapi::Document api;
  oascpp::openapi::Target create_user_target;

  BenchFixtures() {
    auto small_res = oascpp::schema::Schema::compile(build_small_user_schema_doc());
    require(small_res.has_value(), "compile small user schema");
    small_schema = std::move(small_res).value();
    small_instance = build_small_user_instance_doc();
    require(small_schema.validate(small_instance.root()).ok(), "validate small user instance");

    auto wide_res = oascpp::schema::Schema::compile(build_32_props_schema_doc());
    require(wide_res.has_value(), "compile 32-props schema");
    wide_schema = std::move(wide_res).value();
    wide_instance = build_32_props_instance_doc();
    require(wide_schema.validate(wide_instance.root()).ok(), "validate 32-props instance");

    auto pat_res = oascpp::schema::Schema::compile(build_pattern_schema_doc());
    require(pat_res.has_value(), "compile pattern schema");
    pattern_schema = std::move(pat_res).value();
    pattern_instance = build_pattern_instance_doc();
    pattern_uncompiled_opts = oascpp::schema::make_strict_validation_options();
    pattern_precompiled_opts = oascpp::schema::make_strict_validation_options(pattern_schema.compiled());
    require(pattern_schema.validate(pattern_instance.root(), pattern_uncompiled_opts).ok(),
            "validate pattern instance (uncompiled)");
    require(pattern_schema.validate(pattern_instance.root(), pattern_precompiled_opts).ok(),
            "validate pattern instance (precompiled)");

    user_instance = build_bench_user_instance_doc();
    require(bindings
                .bind<BenchAddress>(oascpp::field("zip", &BenchAddress::zip),
                                    oascpp::field("building", &BenchAddress::building))
                .has_value(),
            "bind BenchAddress");
    require(
        bindings
            .bind<BenchUser>(oascpp::field("id", &BenchUser::id), oascpp::field("active", &BenchUser::active),
                             oascpp::field("score", &BenchUser::score), oascpp::field("address", &BenchUser::address))
            .has_value(),
        "bind BenchUser");

    auto api_res = oascpp::openapi::Document::compile(build_openapi_doc());
    require(api_res.has_value(), "compile OpenAPI document");
    api = std::move(api_res).value();

    auto op_res = api.operation("createUser");
    require(op_res.has_value(), "resolve createUser operation");
    auto target_res = op_res->request_body("application/json");
    require(target_res.has_value(), "resolve createUser request body target");
    create_user_target = target_res.value();
  }
};

const BenchFixtures& fixtures() {
  static const BenchFixtures instance;
  return instance;
}

void BM_ValidateSmallObject(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.small_instance.root();
  AllocScope allocs(state);
  for (auto _ : state) {
    auto res = f.small_schema.validate(root);
    benchmark::DoNotOptimize(res);
  }
}

void BM_Validate32PropsObject(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.wide_instance.root();
  AllocScope allocs(state);
  for (auto _ : state) {
    auto res = f.wide_schema.validate(root);
    benchmark::DoNotOptimize(res);
  }
}

void BM_DecodeDynamicBindings(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.user_instance.root();
  AllocScope allocs(state);
  for (auto _ : state) {
    auto res = f.bindings.decode<BenchUser>(root);
    benchmark::DoNotOptimize(res);
  }
}

void BM_DecodeStaticBindings(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.user_instance.root();
  AllocScope allocs(state);
  for (auto _ : state) {
    auto res = oascpp::decode<BenchUser>(root);
    benchmark::DoNotOptimize(res);
  }
}

void BM_OpenApiDecodeRequestDynamic(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.user_instance.root();
  AllocScope allocs(state);
  for (auto _ : state) {
    auto res = f.create_user_target.decode<BenchUser>(root, f.bindings);
    benchmark::DoNotOptimize(res);
  }
}

void BM_OpenApiDecodeRequestStatic(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.user_instance.root();
  AllocScope allocs(state);
  for (auto _ : state) {
    auto res = f.create_user_target.decode<BenchUser>(root);
    benchmark::DoNotOptimize(res);
  }
}

void BM_ValidatePatternUncompiled(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.pattern_instance.root();
  const bool count_allocs = (state.threads() == 1);
  if (count_allocs) {
    g_alloc_count.store(0, std::memory_order_relaxed);
    g_alloc_bytes.store(0, std::memory_order_relaxed);
    g_counting_allocs.store(true, std::memory_order_relaxed);
  }
  for (auto _ : state) {
    auto res = f.pattern_schema.validate(root, f.pattern_uncompiled_opts);
    benchmark::DoNotOptimize(res);
  }
  if (count_allocs) {
    g_counting_allocs.store(false, std::memory_order_relaxed);
    const double iters = state.iterations() > 0 ? static_cast<double>(state.iterations()) : 1.0;
    state.counters["allocs/op"] = static_cast<double>(g_alloc_count.load(std::memory_order_relaxed)) / iters;
    state.counters["bytes/op"] = static_cast<double>(g_alloc_bytes.load(std::memory_order_relaxed)) / iters;
  }
}

void BM_ValidatePatternPrecompiled(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.pattern_instance.root();
  const bool count_allocs = (state.threads() == 1);
  if (count_allocs) {
    g_alloc_count.store(0, std::memory_order_relaxed);
    g_alloc_bytes.store(0, std::memory_order_relaxed);
    g_counting_allocs.store(true, std::memory_order_relaxed);
  }
  for (auto _ : state) {
    auto res = f.pattern_schema.validate(root, f.pattern_precompiled_opts);
    benchmark::DoNotOptimize(res);
  }
  if (count_allocs) {
    g_counting_allocs.store(false, std::memory_order_relaxed);
    const double iters = state.iterations() > 0 ? static_cast<double>(state.iterations()) : 1.0;
    state.counters["allocs/op"] = static_cast<double>(g_alloc_count.load(std::memory_order_relaxed)) / iters;
    state.counters["bytes/op"] = static_cast<double>(g_alloc_bytes.load(std::memory_order_relaxed)) / iters;
  }
}

BENCHMARK(BM_ValidateSmallObject);
BENCHMARK(BM_Validate32PropsObject);
BENCHMARK(BM_ValidatePatternUncompiled)->Threads(1)->Threads(4);
BENCHMARK(BM_ValidatePatternPrecompiled)->Threads(1)->Threads(4);
BENCHMARK(BM_DecodeDynamicBindings);
BENCHMARK(BM_DecodeStaticBindings);
BENCHMARK(BM_OpenApiDecodeRequestDynamic);
BENCHMARK(BM_OpenApiDecodeRequestStatic);

}  // namespace
