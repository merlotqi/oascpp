// Beginner example: the smallest end-to-end oascpp pipeline.
//
// 1. Load an OpenAPI document with the JSON adapter.
// 2. Resolve the request target once.
// 3. Decode each JSON file in data/ into a C++ struct.
//
// Usage: oascpp_example_quickstart <openapi.json> <data-dir>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace jadapter = oascpp::adapters::nlohmann_json;

// The C++ type mirrors the OpenAPI schema in components.schemas.GreetingRequest.
struct GreetingRequest {
  std::string name;
  std::optional<int> age;
};

// Static bindings need no runtime registry. Each field maps an OpenAPI property
// name to a C++ member.
OASCPP_STATIC_BIND(GreetingRequest, oascpp::static_field("name", &GreetingRequest::name),
                   oascpp::static_field("age", &GreetingRequest::age));

namespace {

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

bool contains(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

int report(const std::string& message) {
  std::cerr << "error: " << message << '\n';
  return 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_quickstart <openapi.json> <data-dir>\n";
    return 2;
  }

  const std::filesystem::path spec_path = argv[1];
  const std::filesystem::path data_dir = argv[2];

  std::string error;
  const std::string spec_text = read_file(spec_path, error);
  if (spec_text.empty()) {
    return report(error);
  }

  // Step 1: parse and compile the OpenAPI document in one call.
  auto api = jadapter::load_openapi(spec_text);
  if (!api) {
    return report("load OpenAPI document: " + api.error().message);
  }
  std::cout << "Loaded OpenAPI " << api->openapi_version() << '\n';

  // Step 2: resolve the operation and its request body target once.
  auto operation = api->operation("createGreeting");
  if (!operation) {
    return report("resolve operation: " + operation.error().message);
  }
  auto target = operation->request_body("application/json");
  if (!target) {
    return report("resolve request body: " + target.error().message);
  }

  // Step 3: validate and decode each input using the resolved target.
  std::vector<std::filesystem::path> inputs;
  for (const auto& entry : std::filesystem::directory_iterator(data_dir)) {
    if (entry.is_regular_file() && entry.path().extension() == ".json") {
      inputs.push_back(entry.path());
    }
  }
  std::sort(inputs.begin(), inputs.end());

  std::size_t failures = 0;
  for (const auto& path : inputs) {
    const std::string name = path.stem().string();
    // Check "invalid" first because it contains "valid" as a substring.
    const bool expect_invalid = contains(name, "invalid");
    const bool expect_valid = contains(name, "valid") && !expect_invalid;
    if (!expect_valid && !expect_invalid) {
      return report("input must start with valid or invalid: " + path.string());
    }

    const std::string text = read_file(path, error);
    if (text.empty()) {
      return report(error);
    }
    auto payload = jadapter::try_parse(text);
    if (!payload) {
      return report(path.string() + ": " + payload.error().message);
    }

    // Static binding path: no Bindings instance is needed.
    auto decoded = target->decode<GreetingRequest>(payload->root());

    std::cout << '\n' << name << ": ";
    if (expect_valid) {
      if (decoded) {
        std::cout << "PASS (decoded name='" << decoded->name << "'";
        if (decoded->age.has_value()) {
          std::cout << ", age=" << *decoded->age;
        }
        std::cout << ")\n";
      } else {
        ++failures;
        std::cout << "FAIL (expected valid)\n  " << decoded.error().summary(3) << '\n';
      }
      continue;
    }

    if (decoded) {
      ++failures;
      std::cout << "FAIL (expected invalid)\n";
    } else if (decoded.error().status() == oascpp::ValidationStatus::invalid) {
      std::cout << "PASS (" << oascpp::to_string(decoded.error().status()) << ")\n"
                << "  " << decoded.error().summary(1) << '\n';
    } else {
      ++failures;
      std::cout << "FAIL (expected invalid, got " << oascpp::to_string(decoded.error().status()) << ")\n";
    }
  }

  if (inputs.empty()) {
    return report("no .json inputs under " + data_dir.string());
  }
  return failures == 0 ? 0 : 1;
}
