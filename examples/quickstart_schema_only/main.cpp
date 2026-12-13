// Beginner example: an OpenAPI document with no `paths`, only component schemas.
//
// When a description has no operations, resolve a reusable schema directly:
//
//   api->schema_target("Point")
//
// instead of:
//
//   api->operation(...)->request_body(...)
//
// Usage: oascpp_example_quickstart_schema_only <openapi.json> <data-dir>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <sstream>
#include <string>
#include <vector>

namespace jadapter = oascpp::adapters::nlohmann_json;

// This C++ struct mirrors components.schemas.Point in openapi.json.
struct Point {
  int x = 0;
  int y = 0;
};

OASCPP_STATIC_BIND(Point, oascpp::static_field("x", &Point::x), oascpp::static_field("y", &Point::y));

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
    std::cerr << "usage: oascpp_example_quickstart_schema_only <openapi.json> <data-dir>\n";
    return 2;
  }

  const std::filesystem::path spec_path = argv[1];
  const std::filesystem::path data_dir = argv[2];

  std::string error;
  const std::string spec_text = read_file(spec_path, error);
  if (spec_text.empty()) {
    return report(error);
  }

  auto api = jadapter::load_openapi(spec_text);
  if (!api) {
    return report("load OpenAPI document: " + api.error().message);
  }
  std::cout << "Loaded OpenAPI " << api->openapi_version() << " with " << api->schemas().entry_count()
            << " schema entry/ies\n";

  // Key difference from the request-body quickstart: no operation is needed.
  auto target = api->schema_target("Point");
  if (!target) {
    return report("resolve Point schema: " + target.error().message);
  }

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
    const bool expect_invalid = contains(name, "invalid");
    const bool expect_valid = contains(name, "valid") && !expect_invalid;
    if (!expect_valid && !expect_invalid) {
      return report("input must be named valid* or invalid*: " + path.string());
    }

    const std::string text = read_file(path, error);
    if (text.empty()) {
      return report(error);
    }
    auto payload = jadapter::try_parse(text);
    if (!payload) {
      return report(path.string() + ": " + payload.error().message);
    }

    auto decoded = target->decode<Point>(payload->root());

    std::cout << '\n' << name << ": ";
    if (expect_valid) {
      if (decoded) {
        std::cout << "PASS (decoded Point{x=" << decoded->x << ", y=" << decoded->y << "})\n";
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
