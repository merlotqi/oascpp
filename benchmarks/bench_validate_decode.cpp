#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <oascpp/binding.hpp>
#include <oascpp/document_builder.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/schema.hpp>
#include <string>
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

OASCPP_STATIC_BIND(BenchAddress,
                   oascpp::static_field("zip", &BenchAddress::zip),
                   oascpp::static_field("building", &BenchAddress::building));

OASCPP_STATIC_BIND(BenchUser,
                   oascpp::static_field("id", &BenchUser::id),
                   oascpp::static_field("active", &BenchUser::active),
                   oascpp::static_field("score", &BenchUser::score),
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

template <class Fn>
void run_bench(const char* name, std::size_t iterations, Fn&& fn) {
  volatile std::uint64_t sink = 0;

  const std::size_t warmup = iterations / 10;
  for (std::size_t i = 0; i < warmup; ++i) {
    sink = sink + static_cast<std::uint64_t>(fn());
  }

  g_alloc_count.store(0, std::memory_order_relaxed);
  g_alloc_bytes.store(0, std::memory_order_relaxed);
  g_counting_allocs.store(true, std::memory_order_relaxed);

  const auto start = std::chrono::steady_clock::now();
  for (std::size_t i = 0; i < iterations; ++i) {
    sink = sink + static_cast<std::uint64_t>(fn());
  }
  const auto end = std::chrono::steady_clock::now();

  g_counting_allocs.store(false, std::memory_order_relaxed);

  const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
  const double ns_per_op = static_cast<double>(elapsed_ns) / static_cast<double>(iterations);
  const double allocs_per_op =
      static_cast<double>(g_alloc_count.load(std::memory_order_relaxed)) / static_cast<double>(iterations);
  const double bytes_per_op =
      static_cast<double>(g_alloc_bytes.load(std::memory_order_relaxed)) / static_cast<double>(iterations);

  std::printf("%-36s %10.2f %10.2f %10.2f\n", name, ns_per_op, allocs_per_op, bytes_per_op);
  if (sink == 0xFFFFFFFFFFFFFFFFULL) {
    std::printf("sink=%llu\n", static_cast<unsigned long long>(sink));
  }
}

void require(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "Benchmark setup check failed: %s\n", what);
    std::exit(1);
  }
}

}  // namespace

int main() {
  // 1. Small object schema & instance
  auto small_schema_res = oascpp::schema::Schema::compile(build_small_user_schema_doc());
  require(small_schema_res.has_value(), "compile small user schema");
  const auto small_schema = std::move(small_schema_res).value();
  const auto small_instance = build_small_user_instance_doc();
  const auto small_root = small_instance.root();
  require(small_schema.validate(small_root).ok(), "validate small user instance");

  // 2. 32-property object schema & instance
  auto wide_schema_res = oascpp::schema::Schema::compile(build_32_props_schema_doc());
  require(wide_schema_res.has_value(), "compile 32-props schema");
  const auto wide_schema = std::move(wide_schema_res).value();
  const auto wide_instance = build_32_props_instance_doc();
  const auto wide_root = wide_instance.root();
  require(wide_schema.validate(wide_root).ok(), "validate 32-props instance");

  // 3 & 4. Dynamic & static bindings on BenchUser
  const auto user_instance = build_bench_user_instance_doc();
  const auto user_root = user_instance.root();

  oascpp::Bindings bindings;
  require(bindings.bind<BenchAddress>(oascpp::field("zip", &BenchAddress::zip),
                                      oascpp::field("building", &BenchAddress::building))
              .has_value(),
          "bind BenchAddress");
  require(bindings.bind<BenchUser>(oascpp::field("id", &BenchUser::id),
                                   oascpp::field("active", &BenchUser::active),
                                   oascpp::field("score", &BenchUser::score),
                                   oascpp::field("address", &BenchUser::address))
              .has_value(),
          "bind BenchUser");

  {
    const auto dyn = bindings.decode<BenchUser>(user_root);
    require(dyn.has_value() && dyn.value().id == 1001 && dyn.value().address.zip == 94043,
            "dynamic decode BenchUser");
    const auto sta = oascpp::decode<BenchUser>(user_root);
    require(sta.has_value() && sta.value().id == 1001 && sta.value().address.zip == 94043,
            "static decode BenchUser");
  }

  // 5 & 6. OpenAPI request body decode (dynamic & static)
  auto api_res = oascpp::openapi::Document::compile(build_openapi_doc());
  require(api_res.has_value(), "compile OpenAPI document");
  const auto api = std::move(api_res).value();
  {
    const auto dyn = api.decode_request_body<BenchUser>("createUser", "application/json", user_root, bindings);
    require(dyn.has_value() && dyn.value().id == 1001 && dyn.value().address.building == 1600,
            "openapi dynamic decode_request_body");
    const auto sta = api.decode_request_body<BenchUser>("createUser", "application/json", user_root);
    require(sta.has_value() && sta.value().id == 1001 && sta.value().address.building == 1600,
            "openapi static decode_request_body");
  }

  std::printf("%-36s %10s %10s %10s\n", "benchmark", "ns/op", "allocs/op", "bytes/op");
  std::printf("%-36s %10s %10s %10s\n", "------------------------------------", "----------", "----------",
              "----------");

  constexpr std::size_t kIters = 200000;

  run_bench("validate_small_object (flag)", kIters, [&]() -> std::uint64_t {
    const auto res = small_schema.validate(small_root);
    return res.ok() ? 1ULL : 0ULL;
  });

  run_bench("validate_32_props_object (flag)", kIters, [&]() -> std::uint64_t {
    const auto res = wide_schema.validate(wide_root);
    return res.ok() ? 1ULL : 0ULL;
  });

  run_bench("decode_dynamic_bindings", kIters, [&]() -> std::uint64_t {
    const auto res = bindings.decode<BenchUser>(user_root);
    return res.has_value() ? static_cast<std::uint64_t>(res.value().id + res.value().address.zip) : 0ULL;
  });

  run_bench("decode_static_bindings", kIters, [&]() -> std::uint64_t {
    const auto res = oascpp::decode<BenchUser>(user_root);
    return res.has_value() ? static_cast<std::uint64_t>(res.value().id + res.value().address.zip) : 0ULL;
  });

  run_bench("openapi_decode_request_dynamic", kIters, [&]() -> std::uint64_t {
    const auto res = api.decode_request_body<BenchUser>("createUser", "application/json", user_root, bindings);
    return res.has_value() ? static_cast<std::uint64_t>(res.value().id + res.value().address.zip) : 0ULL;
  });

  run_bench("openapi_decode_request_static", kIters, [&]() -> std::uint64_t {
    const auto res = api.decode_request_body<BenchUser>("createUser", "application/json", user_root);
    return res.has_value() ? static_cast<std::uint64_t>(res.value().id + res.value().address.zip) : 0ULL;
  });

  return 0;
}
