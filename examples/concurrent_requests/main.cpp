// Example: many worker threads validate and decode against one shared
// OpenAPI Document, compiled schema graph, and runtime Bindings registry.
//
// A service resolves the `submitOrder` request Target and builds its binding
// registry once at startup, then shares them read-only across a worker pool.
// Every worker runs the same request stream through both decode paths:
//
//   - Target::decode<OrderRequest>(input)            (compile-time BindingTraits)
//   - Target::decode<OrderRequest>(input, bindings)  (runtime Bindings registry)
//
// Per-request state lives in per-call contexts, so concurrent calls do not
// share diagnostics, path stacks, or decode buffers. Before starting the pool
// the example computes a single-threaded reference for every input; each worker
// checks that both decoders agree with that reference and with each other, and
// that rejected inputs report the same error code on every thread.
//
// Usage: oascpp_example_concurrent_requests <openapi.json> <data-dir>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/value.hpp>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace js = oascpp::schema;
namespace oa = oascpp::openapi;
namespace jadapter = oascpp::adapters::nlohmann_json;

using oascpp::Bindings;
using oascpp::Result;

enum class CustomerTier {
  standard,
  gold,
  platinum,
};

struct Customer {
  std::string name;
  std::string email;
  CustomerTier tier = CustomerTier::standard;
};

struct OrderItem {
  std::string sku;
  int quantity = 0;
  double unit_price = 0.0;
  bool gift_wrap = false;
};

struct Shipping {
  std::string country;
  std::string postal_code;
  bool expedited = false;
};

struct OrderRequest {
  std::string order_id;
  Customer customer;
  std::vector<OrderItem> items;
  Shipping shipping;
  std::optional<std::string> note;
  std::optional<std::string> coupon;
};

bool operator==(const Customer& lhs, const Customer& rhs) {
  return lhs.name == rhs.name && lhs.email == rhs.email && lhs.tier == rhs.tier;
}

bool operator==(const OrderItem& lhs, const OrderItem& rhs) {
  return lhs.sku == rhs.sku && lhs.quantity == rhs.quantity && lhs.unit_price == rhs.unit_price &&
         lhs.gift_wrap == rhs.gift_wrap;
}

bool operator==(const Shipping& lhs, const Shipping& rhs) {
  return lhs.country == rhs.country && lhs.postal_code == rhs.postal_code && lhs.expedited == rhs.expedited;
}

bool operator==(const OrderRequest& lhs, const OrderRequest& rhs) {
  return lhs.order_id == rhs.order_id && lhs.customer == rhs.customer && lhs.items == rhs.items &&
         lhs.shipping == rhs.shipping && lhs.note == rhs.note && lhs.coupon == rhs.coupon;
}

OASCPP_STATIC_ENUM(CustomerTier, oascpp::enum_entry<CustomerTier>("standard", CustomerTier::standard),
                   oascpp::enum_entry<CustomerTier>("gold", CustomerTier::gold),
                   oascpp::enum_entry<CustomerTier>("platinum", CustomerTier::platinum));

OASCPP_STATIC_BIND(Customer, oascpp::static_field("name", &Customer::name),
                   oascpp::static_field("email", &Customer::email), oascpp::static_field("tier", &Customer::tier));

OASCPP_STATIC_BIND(OrderItem, oascpp::static_field("sku", &OrderItem::sku),
                   oascpp::static_field("quantity", &OrderItem::quantity),
                   oascpp::static_field("unitPrice", &OrderItem::unit_price),
                   oascpp::static_field("giftWrap", &OrderItem::gift_wrap));

OASCPP_STATIC_BIND(Shipping, oascpp::static_field("country", &Shipping::country),
                   oascpp::static_field("postalCode", &Shipping::postal_code),
                   oascpp::static_field("expedited", &Shipping::expedited));

OASCPP_STATIC_BIND(OrderRequest, oascpp::static_field("orderId", &OrderRequest::order_id),
                   oascpp::static_field("customer", &OrderRequest::customer),
                   oascpp::static_field("items", &OrderRequest::items),
                   oascpp::static_field("shipping", &OrderRequest::shipping),
                   oascpp::static_field("note", &OrderRequest::note),
                   oascpp::static_field("coupon", &OrderRequest::coupon));

namespace {

struct InputCase {
  std::string name;
  bool expect_valid = false;
  oascpp::ParsedDocument document;
};

struct Expected {
  bool valid = false;
  std::error_code code;
  OrderRequest decoded;
};

Result<void> register_runtime_bindings(Bindings& bindings) {
  Result<void> ok = bindings.bind_enum<CustomerTier>(
      {{"standard", CustomerTier::standard}, {"gold", CustomerTier::gold}, {"platinum", CustomerTier::platinum}});
  if (!ok) {
    return ok;
  }
  ok = bindings.bind<Customer>(oascpp::field("name", &Customer::name), oascpp::field("email", &Customer::email),
                               oascpp::field("tier", &Customer::tier));
  if (!ok) {
    return ok;
  }
  ok = bindings.bind<OrderItem>(oascpp::field("sku", &OrderItem::sku), oascpp::field("quantity", &OrderItem::quantity),
                                oascpp::field("unitPrice", &OrderItem::unit_price),
                                oascpp::field("giftWrap", &OrderItem::gift_wrap));
  if (!ok) {
    return ok;
  }
  ok = bindings.bind<Shipping>(oascpp::field("country", &Shipping::country),
                               oascpp::field("postalCode", &Shipping::postal_code),
                               oascpp::field("expedited", &Shipping::expedited));
  if (!ok) {
    return ok;
  }
  ok = bindings.bind<OrderRequest>(
      oascpp::field("orderId", &OrderRequest::order_id), oascpp::field("customer", &OrderRequest::customer),
      oascpp::field("items", &OrderRequest::items), oascpp::field("shipping", &OrderRequest::shipping),
      oascpp::field("note", &OrderRequest::note), oascpp::field("coupon", &OrderRequest::coupon));
  if (!ok) {
    return ok;
  }
  return bindings.verify<OrderRequest>();
}

// Runs both decoders once and checks they agree with the single-threaded
// reference and with each other.
bool matches_reference(const oa::Target& target, const Bindings& bindings, const InputCase& input,
                       const Expected& expected) {
  const auto static_decoded = target.decode<OrderRequest>(input.document.root());
  const auto runtime_decoded = target.decode<OrderRequest>(input.document.root(), bindings);
  if (static_decoded.has_value() != expected.valid || runtime_decoded.has_value() != expected.valid) {
    return false;
  }
  if (expected.valid) {
    return *static_decoded == *runtime_decoded && *static_decoded == expected.decoded;
  }
  return static_decoded.error().first_error_code() == expected.code &&
         runtime_decoded.error().first_error_code() == expected.code;
}

std::string read_file(const std::filesystem::path& path, std::string& error) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    error = "cannot open " + path.string();
    return {};
  }
  std::ostringstream buffer;
  buffer << stream.rdbuf();
  return buffer.str();
}

int report(const std::string& message) {
  std::cerr << "error: " << message << '\n';
  return 1;
}

bool starts_with(std::string_view text, std::string_view prefix) {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_concurrent_requests <openapi.json> <data-dir>\n";
    return 2;
  }

  const std::filesystem::path document_path = argv[1];
  const std::filesystem::path data_dir = argv[2];

  std::string error;
  const std::string document_text = read_file(document_path, error);
  if (document_text.empty()) {
    return report(error);
  }

  // Strict validation: format assertions plus the compiled ECMA-262 regex table.
  oa::CompileOptions compile_options;
  compile_options.base_uri = "https://example.com/concurrent-requests/openapi.json";
  compile_options.validation_options = js::make_strict_validation_options();
  auto api = jadapter::load_openapi(document_text, std::move(compile_options));
  if (!api) {
    return report("load openapi document: " + api.error().message);
  }
  std::cout << "loaded OpenAPI " << api->openapi_version() << " from " << document_path.filename().string() << "\n\n";

  auto operation = api->operation("submitOrder");
  if (!operation) {
    return report("resolve operation: " + operation.error().message);
  }
  auto target_result = operation->request_body("application/json");
  if (!target_result) {
    return report("resolve request body: " + target_result.error().message);
  }
  const oa::Target target = *target_result;

  Bindings registry;
  const Result<void> bound = register_runtime_bindings(registry);
  if (!bound) {
    return report("register runtime bindings: " + bound.error().message);
  }
  // Built once, then shared read-only by every worker thread.
  const Bindings& bindings = registry;

  std::vector<std::filesystem::path> paths;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(data_dir)) {
    if (entry.is_regular_file() && entry.path().extension() == ".json") {
      paths.push_back(entry.path());
    }
  }
  std::sort(paths.begin(), paths.end());
  if (paths.empty()) {
    return report("no .json inputs under " + data_dir.string());
  }

  std::vector<InputCase> cases;
  cases.reserve(paths.size());
  for (const std::filesystem::path& path : paths) {
    const std::string name = path.filename().string();
    const bool expect_valid = starts_with(name, "valid-");
    if (!expect_valid && !starts_with(name, "invalid-")) {
      return report("input must start with valid- or invalid-: " + name);
    }
    const std::string text = read_file(path, error);
    if (text.empty()) {
      return report(error);
    }
    auto payload = jadapter::try_parse(text);
    if (!payload) {
      return report(name + ": " + payload.error().message);
    }
    cases.push_back(InputCase{name, expect_valid, std::move(*payload)});
  }

  // Single-threaded reference pass.
  std::vector<Expected> expected;
  expected.reserve(cases.size());
  std::cout << "reference (single-threaded):\n";
  for (const InputCase& input : cases) {
    Expected entry;
    entry.valid = input.expect_valid;
    const auto static_decoded = target.decode<OrderRequest>(input.document.root());
    const auto runtime_decoded = target.decode<OrderRequest>(input.document.root(), bindings);
    if (static_decoded.has_value() != input.expect_valid || runtime_decoded.has_value() != input.expect_valid) {
      return report(input.name + ": reference decode disagreed with the file name prefix");
    }
    if (entry.valid) {
      if (!(*static_decoded == *runtime_decoded)) {
        return report(input.name + ": static and runtime decoders disagreed");
      }
      entry.decoded = *static_decoded;
      std::cout << "  " << input.name << ": valid (" << entry.decoded.items.size() << " items, order "
                << entry.decoded.order_id << ")\n";
    } else {
      entry.code = static_decoded.error().first_error_code();
      if (runtime_decoded.error().first_error_code() != entry.code) {
        return report(input.name + ": static and runtime decoders reported different errors");
      }
      std::cout << "  " << input.name << ": rejected (" << entry.code.message() << ")\n";
    }
    expected.push_back(std::move(entry));
  }

  const unsigned hardware = std::thread::hardware_concurrency();
  const unsigned workers = std::max(2u, std::min(8u, hardware == 0 ? 4u : hardware));
  const int kIterations = 25;
  std::cout << "\nrunning " << workers << " worker threads x " << kIterations << " iterations over " << cases.size()
            << " inputs...\n";

  std::atomic<std::size_t> operations{0};
  std::atomic<std::size_t> failures{0};
  std::vector<std::thread> threads;
  threads.reserve(workers);
  for (unsigned worker = 0; worker < workers; ++worker) {
    threads.emplace_back(
        [&target, &bindings, &cases, &expected, &operations, &failures, worker, iterations = kIterations]() {
      for (int iteration = 0; iteration < iterations; ++iteration) {
        for (std::size_t offset = 0; offset < cases.size(); ++offset) {
          // Stagger the starting input per worker so threads do not walk the
          // same fixture in lockstep.
          const std::size_t index = (offset + worker + static_cast<std::size_t>(iteration)) % cases.size();
          if (!matches_reference(target, bindings, cases[index], expected[index])) {
            failures.fetch_add(1, std::memory_order_relaxed);
          }
          operations.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }

  const std::size_t failed = failures.load();
  const std::size_t total = operations.load();
  std::cout << "\n"
            << cases.size() << " inputs x " << workers << " threads x " << kIterations << " iterations = " << total
            << " concurrent rounds (" << total * 2 << " decodes), " << failed << " failures\n";
  if (failed != 0) {
    return 1;
  }
  std::cout << "PASS: every worker matched the single-threaded reference on both decode paths\n";
  return 0;
}
