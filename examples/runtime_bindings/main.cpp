// Example: two wire formats, one C++ struct, decoded through two runtime
// `Bindings` registries.
//
// A compile-time binding is one `BindingTraits<T>` specialisation per type, so a
// struct can have exactly one field map. That is the right default, but it
// cannot express "the same struct, described by two different documents". The
// runtime registry can: `Bindings` is an ordinary value, so an application can
// build as many as it needs -- each with its own name table -- and choose one
// per request.
//
// This example demonstrates three things the compile-time path cannot do:
//
//   1. `Order` is registered twice: once with camelCase names for the current
//      `Order` schema, once with snake_case names for `LegacyOrder`. Both
//      decode into the same struct, and the two results must agree.
//   2. `verify<Order>()` proves at startup that the whole registration graph
//      (Order -> Address -> Priority) is complete. A deliberately incomplete
//      registry is rejected here, before any request is served.
//   3. Registration is split into small functions that only need the registry
//      and a name table. Real code puts each of them in the module that owns
//      the type; nothing has to be visible where the decode call is written.
//
// Usage: oascpp_example_runtime_bindings <openapi.json> <data-dir>

#include <algorithm>
#include <cstdint>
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
#include <utility>
#include <vector>

namespace js = oascpp::schema;
namespace oa = oascpp::openapi;
namespace jadapter = oascpp::adapters::nlohmann_json;

using oascpp::Bindings;
using oascpp::field;
using oascpp::Result;

namespace {

// ---------------------------------------------------------------------------
// The domain model. Nothing here mentions JSON: the struct is written once and
// stays independent of how a document happens to name its properties.
// ---------------------------------------------------------------------------

enum class Priority {
  standard,
  express
};

struct Address {
  std::string line1;
  std::string city;
  std::string postal_code;
};

struct Order {
  std::string order_id;
  std::string customer;
  std::int64_t amount_cents = 0;
  std::string currency;
  Priority priority = Priority::standard;
  Address ship_to;
  std::optional<std::string> coupon;
};

bool operator==(const Address& lhs, const Address& rhs) {
  return lhs.line1 == rhs.line1 && lhs.city == rhs.city && lhs.postal_code == rhs.postal_code;
}

bool operator==(const Order& lhs, const Order& rhs) {
  return lhs.order_id == rhs.order_id && lhs.customer == rhs.customer && lhs.amount_cents == rhs.amount_cents &&
         lhs.currency == rhs.currency && lhs.priority == rhs.priority && lhs.ship_to == rhs.ship_to &&
         lhs.coupon == rhs.coupon;
}

// ---------------------------------------------------------------------------
// The two name tables. This is the whole difference between the dialects: the
// C++ types above are identical, only the mapping from JSON name to member
// changes. `field()` borrows these views only until bind() returns, and
// Bindings copies every name into owned storage, so string literals are safe.
// ---------------------------------------------------------------------------

struct Names {
  std::string_view order_id;
  std::string_view customer;
  std::string_view amount_cents;
  std::string_view currency;
  std::string_view priority;
  std::string_view ship_to;
  std::string_view coupon;
  std::string_view line1;
  std::string_view city;
  std::string_view postal_code;
};

constexpr Names canonical_names() {
  Names names{};
  names.order_id = "orderId";
  names.customer = "customer";
  names.amount_cents = "amountCents";
  names.currency = "currency";
  names.priority = "priority";
  names.ship_to = "shippingAddress";
  names.coupon = "coupon";
  names.line1 = "line1";
  names.city = "city";
  names.postal_code = "postalCode";
  return names;
}

constexpr Names legacy_names() {
  Names names{};
  names.order_id = "order_id";
  names.customer = "customer_name";
  names.amount_cents = "amount_cents";
  names.currency = "currency_code";
  names.priority = "priority_level";
  names.ship_to = "ship_to";
  names.coupon = "coupon";
  names.line1 = "address_line";
  names.city = "city";
  names.postal_code = "zip";
  return names;
}

// ---------------------------------------------------------------------------
// Registration units. Each one is self-contained: it needs the registry and
// the names it cares about, and nothing else. Splitting them this way is what
// lets a large application assemble one registry out of several modules.
// ---------------------------------------------------------------------------

Result<void> register_priority(Bindings& bindings) {
  return bindings.bind_enum<Priority>({{"standard", Priority::standard}, {"express", Priority::express}});
}

Result<void> register_address(Bindings& bindings, const Names& names) {
  return bindings.bind<Address>(field(names.line1, &Address::line1), field(names.city, &Address::city),
                                field(names.postal_code, &Address::postal_code));
}

Result<void> register_order(Bindings& bindings, const Names& names) {
  return bindings.bind<Order>(field(names.order_id, &Order::order_id), field(names.customer, &Order::customer),
                              field(names.amount_cents, &Order::amount_cents), field(names.currency, &Order::currency),
                              field(names.priority, &Order::priority), field(names.ship_to, &Order::ship_to),
                              field(names.coupon, &Order::coupon));
}

// The order of these calls is irrelevant to correctness: bind() only records
// decoders, it never resolves nested types. verify<T>() is what checks the
// graph, and it runs once, after every unit has been installed.
Result<void> build_registry(Bindings& bindings, const Names& names) {
  if (auto result = register_priority(bindings); !result) {
    return result;
  }
  if (auto result = register_address(bindings, names); !result) {
    return result;
  }
  return register_order(bindings, names);
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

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

std::string_view name_of(Priority priority) noexcept {
  return priority == Priority::express ? std::string_view{"express"} : std::string_view{"standard"};
}

std::string code_of(const oascpp::ValidationResult& result) {
  if (result.first_error() != nullptr) {
    return result.first_error_code().message();
  }
  return std::string(oascpp::to_string(result.status()));
}

void print_order(const Order& order) {
  std::cout << "     order " << order.order_id << " for " << order.customer << ": " << order.amount_cents << " "
            << order.currency << " (minor units), priority " << name_of(order.priority) << '\n';
  std::cout << "     ship to " << order.ship_to.line1 << ", " << order.ship_to.city << " " << order.ship_to.postal_code
            << "; coupon " << (order.coupon.has_value() ? *order.coupon : std::string("<none>")) << '\n';
}

// <dialect>-<expectation>[-<code>].json
//
//   canonical-valid.json                     schema accepts, decode succeeds
//   canonical-invalid-object_required.json   schema rejects with object_required
//   legacy-decode-enum_mismatch.json         schema accepts, the binding rejects
//
// The third shape is the interesting one: it is the case only the decoder can
// catch, because the legacy schema deliberately types `priority_level` as a
// free-form string.
struct CaseFile {
  std::string dialect;
  std::string expectation;
  std::string detail;
};

bool parse_case_name(const std::string& stem, CaseFile& out) {
  const std::size_t first = stem.find('-');
  if (first == std::string::npos) {
    return false;
  }
  const std::size_t second = stem.find('-', first + 1);
  out.dialect = stem.substr(0, first);
  if (second == std::string::npos) {
    out.expectation = stem.substr(first + 1);
    return true;
  }
  out.expectation = stem.substr(first + 1, second - first - 1);
  out.detail = stem.substr(second + 1);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_runtime_bindings <openapi.json> <data-dir>\n";
    return 2;
  }

  const std::filesystem::path document_path = argv[1];
  const std::filesystem::path data_dir = argv[2];

  std::string error;
  const std::string document_text = read_file(document_path, error);
  if (document_text.empty()) {
    return report(error);
  }

  oa::CompileOptions compile_options;
  compile_options.base_uri = "https://example.com/runtime-bindings/openapi.json";
  compile_options.validation_options = js::make_strict_validation_options();

  auto api = jadapter::load_openapi(document_text, std::move(compile_options));
  if (!api) {
    return report("load openapi document: " + api.error().message);
  }
  std::cout << "loaded OpenAPI " << api->openapi_version() << " with " << api->schemas().entry_count()
            << " schema entry/ies from " << document_path.filename().string() << "\n\n";

  // Step 1: build two independent registries over the same C++ types.
  Bindings canonical;
  Bindings legacy;
  if (auto result = build_registry(canonical, canonical_names()); !result) {
    return report("register canonical names: " + result.error().message);
  }
  if (auto result = build_registry(legacy, legacy_names()); !result) {
    return report("register legacy names: " + result.error().message);
  }
  std::cout << "canonical registry: orderId, customer, amountCents, currency, priority, shippingAddress, coupon\n";
  std::cout << "legacy registry:    order_id, customer_name, amount_cents, currency_code, priority_level, "
               "ship_to, coupon\n";
  std::cout << "both registries map the same Order, Address and Priority C++ types\n\n";

  // Step 2: prove both graphs are complete. verify() is separate from bind()
  // precisely so that a set of registrations can be assembled in any order and
  // then checked once, at startup.
  struct RegistryRef {
    std::string_view label;
    const Bindings* registry;
  };
  const RegistryRef registries[] = {{"canonical", &canonical}, {"legacy", &legacy}};
  for (const RegistryRef& entry : registries) {
    auto check = entry.registry->verify<Order>();
    if (!check) {
      return report(std::string(entry.label) + " registry is incomplete: " + check.error().message);
    }
  }
  std::cout << "verify<Order>() passed for both registries (Order -> Address -> Priority)\n";

  // The check has teeth. Here Address is deliberately never registered, and
  // verify() refuses the registry before the first request is served -- instead
  // of surfacing a "no registered object binding" diagnostic per request.
  {
    Bindings incomplete;
    if (auto result = register_priority(incomplete); !result) {
      return report(result.error().message);
    }
    if (auto result = register_order(incomplete, canonical_names()); !result) {
      return report(result.error().message);
    }
    auto check = incomplete.verify<Order>();
    if (check) {
      return report("an incomplete registry passed verification");
    }
    std::cout << "an incomplete registry was rejected at startup: " << check.error().message << "\n\n";
  }

  // Step 3: resolve both schema targets once.
  auto canonical_target = api->schema_target("Order");
  if (!canonical_target) {
    return report("resolve Order: " + canonical_target.error().message);
  }
  auto legacy_target = api->schema_target("LegacyOrder");
  if (!legacy_target) {
    return report("resolve LegacyOrder: " + legacy_target.error().message);
  }

  std::vector<std::filesystem::path> inputs;
  for (const std::filesystem::directory_entry& candidate : std::filesystem::directory_iterator(data_dir)) {
    if (candidate.is_regular_file() && candidate.path().extension() == ".json") {
      inputs.push_back(candidate.path());
    }
  }
  std::sort(inputs.begin(), inputs.end());
  if (inputs.empty()) {
    return report("no .json inputs under " + data_dir.string());
  }

  std::optional<Order> canonical_value;
  std::optional<Order> legacy_value;
  std::size_t checks = 0;
  std::size_t failures = 0;

  for (const std::filesystem::path& path : inputs) {
    const std::string name = path.stem().string();

    CaseFile shape;
    if (!parse_case_name(name, shape)) {
      return report("unrecognised case file " + path.filename().string());
    }
    const bool is_canonical = shape.dialect == "canonical";
    if (!is_canonical && shape.dialect != "legacy") {
      return report(path.filename().string() + ": unknown dialect " + shape.dialect);
    }
    const bool expects_valid = shape.expectation == "valid";
    const bool expects_rejection = shape.expectation == "invalid";
    const bool expects_decode_error = shape.expectation == "decode";
    if (!expects_valid && !expects_rejection && !expects_decode_error) {
      return report(path.filename().string() + ": unknown expectation " + shape.expectation);
    }
    if (!expects_valid && shape.detail.empty()) {
      return report(path.filename().string() + ": missing expected error code");
    }

    const oa::Target& target = is_canonical ? *canonical_target : *legacy_target;
    const Bindings& registry = is_canonical ? canonical : legacy;

    const std::string text = read_file(path, error);
    if (text.empty()) {
      return report(error);
    }
    auto parsed = jadapter::try_parse(text);
    if (!parsed) {
      return report(path.filename().string() + ": " + parsed.error().message);
    }
    const oascpp::ParsedDocument instance = std::move(*parsed);

    // Validate and decode are called separately so the example can tell the two
    // failure layers apart. Target::decode() would do the validation itself.
    const oascpp::ValidationResult validation = target.validate(instance.root());
    auto decoded = target.decode<Order>(instance.root(), registry);
    ++checks;

    if (expects_valid) {
      if (validation.ok() && decoded) {
        std::cout << "PASS " << name << " (" << shape.dialect << ", decoded)\n";
        print_order(*decoded);
        (is_canonical ? canonical_value : legacy_value) = std::move(*decoded);
      } else {
        ++failures;
        std::cout << "FAIL " << name << ": expected a successful decode\n";
        std::cout << "     " << (validation.ok() ? decoded.error().summary(1) : validation.summary(1)) << '\n';
      }
      continue;
    }

    if (expects_rejection) {
      if (validation.ok()) {
        ++failures;
        std::cout << "FAIL " << name << ": the schema accepted an instance it should reject with " << shape.detail
                  << '\n';
      } else if (code_of(validation) != shape.detail) {
        ++failures;
        std::cout << "FAIL " << name << ": expected " << shape.detail << ", got " << code_of(validation) << '\n'
                  << "     " << validation.summary(1) << '\n';
      } else if (decoded) {
        ++failures;
        std::cout << "FAIL " << name << ": decode produced a value for an instance the schema rejected\n";
      } else {
        std::cout << "PASS " << name << " (schema rejected: " << shape.detail << ")\n";
        std::cout << "     " << validation.summary(1) << '\n';
      }
      continue;
    }

    // expects_decode_error: the schema is satisfied, so only the binding layer
    // can reject this input. That is the case the compile-time path cannot
    // express, because a static binding has exactly one field/enum map.
    if (!validation.ok()) {
      ++failures;
      std::cout << "FAIL " << name << ": the schema should accept this input, but it reported " << code_of(validation)
                << '\n'
                << "     " << validation.summary(1) << '\n';
      continue;
    }
    if (decoded) {
      ++failures;
      std::cout << "FAIL " << name << ": expected the binding layer to reject this input\n";
      continue;
    }
    const std::string actual = code_of(decoded.error());
    if (actual != shape.detail) {
      ++failures;
      std::cout << "FAIL " << name << ": expected binding error " << shape.detail << ", got " << actual << '\n'
                << "     " << decoded.error().summary(1) << '\n';
      continue;
    }
    std::cout << "PASS " << name << " (schema accepted, binding rejected: " << actual << ")\n";
    std::cout << "     " << decoded.error().summary(1) << '\n';
  }

  // The payoff: the two dialects spell the same order differently, so one struct
  // must come out of both registries unchanged.
  bool dialects_agree = true;
  if (canonical_value.has_value() && legacy_value.has_value()) {
    dialects_agree = *canonical_value == *legacy_value;
    std::cout << '\n' << (dialects_agree ? "PASS" : "FAIL") << " both dialects decoded to the same Order value\n";
  }

  std::cout << '\n' << (checks - failures) << "/" << checks << " inputs passed\n";
  return failures == 0 && dialects_agree ? 0 : 1;
}
