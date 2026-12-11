// Example runner: compile the Petstore OpenAPI document with oascpp, then replay
// the validation cases stored in data/petstore-cases.json.
//
// Usage: oascpp_example_petstore <openapi.json> <data-dir>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/document_builder.hpp>
#include <oascpp/error.hpp>
#include <oascpp/schema/compiler.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/inspect.hpp>
#include <oascpp/schema/schema.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <oascpp/schema/validator.hpp>
#include <oascpp/value.hpp>

namespace js = oascpp::schema;
namespace jadapter = oascpp::adapters::nlohmann_json;
using nlohmann::json;

namespace {

constexpr std::string_view kBaseUri = "https://example.com/petstore/openapi.json";
constexpr std::string_view kLocationUri = "https://example.com/petstore/schemas/location.json";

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

js::AccessMode parse_access(std::string_view access) {
  if (access == "request") {
    return js::AccessMode::request;
  }
  if (access == "response") {
    return js::AccessMode::response;
  }
  return js::AccessMode::none;
}

std::uint8_t type_bit(std::string_view name) {
  if (name == "null") return js::type_bit_null;
  if (name == "boolean") return js::type_bit_boolean;
  if (name == "object") return js::type_bit_object;
  if (name == "array") return js::type_bit_array;
  if (name == "number") return js::type_bit_number;
  if (name == "string") return js::type_bit_string;
  if (name == "integer") return js::type_bit_integer;
  return 0;
}

int report(std::string_view message) {
  std::cerr << "error: " << message << '\n';
  return 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_petstore <openapi.json> <data-dir>\n";
    return 2;
  }

  std::string error;
  const std::filesystem::path document_path = argv[1];
  const std::filesystem::path data_dir = argv[2];
  const std::filesystem::path cases_path = data_dir / "petstore-cases.json";
  const std::filesystem::path location_path =
      document_path.parent_path() / "schemas" / "location.json";

  const std::string document_text = read_file(document_path, error);
  if (document_text.empty()) return report(error);
  const std::string location_text = read_file(location_path, error);
  if (location_text.empty()) return report(error);
  const std::string cases_text = read_file(cases_path, error);
  if (cases_text.empty()) return report(error);

  auto parsed_document = jadapter::try_parse(document_text);
  if (!parsed_document) return report("openapi document: " + parsed_document.error().message);
  auto parsed_location = jadapter::try_parse(location_text);
  if (!parsed_location) return report("location schema: " + parsed_location.error().message);

  oascpp::ParsedDocument root_document = std::move(parsed_document.value());
  auto location_document =
      std::make_shared<const oascpp::ParsedDocument>(std::move(parsed_location.value()));

  json cases;
  try {
    cases = json::parse(cases_text);
  } catch (const json::exception& exception) {
    return report(std::string("cases file: ") + exception.what());
  }

  js::CompileOptions options;
  options.base_uri = std::string(kBaseUri);
  options.default_dialect = js::Dialect::openapi31;

  js::SchemaCompileSession session(root_document, options);
  const auto registered = session.add_document(kLocationUri, location_document);
  if (!registered) return report("location schema: " + registered.error().message);

  std::map<std::string, js::SchemaId> schema_ids;
  for (const json& entry : cases.at("cases")) {
    const std::string reference = entry.at("schema").get<std::string>();
    if (schema_ids.count(reference) != 0) continue;
    auto compiled = session.add_entry_by_reference(reference, kBaseUri);
    if (!compiled) return report("compile " + reference + ": " + compiled.error().message);
    schema_ids.emplace(reference, compiled.value());
  }
  for (const json& entry : cases.at("introspection")) {
    const std::string reference = entry.at("schema").get<std::string>();
    if (schema_ids.count(reference) != 0) continue;
    auto compiled = session.add_entry_by_reference(reference, kBaseUri);
    if (!compiled) return report("compile " + reference + ": " + compiled.error().message);
    schema_ids.emplace(reference, compiled.value());
  }

  auto finished = std::move(session).finish();
  if (!finished) return report("finish: " + finished.error().message);
  const js::CompiledSchema schema = std::move(finished.value());

  std::cout << "compiled " << schema.entry_count() << " schema(s) from "
            << document_path.string() << '\n';

  std::size_t checks = 0;
  std::size_t failures = 0;
  for (const json& entry : cases.at("cases")) {
    const std::string name = entry.at("name").get<std::string>();
    const std::string reference = entry.at("schema").get<std::string>();
    const std::string expected = entry.at("expect").get<std::string>();
    const std::string access_name = entry.value("access", std::string("none"));
    const js::AccessMode access = parse_access(access_name);

    oascpp::DocumentBuilder builder;
    [[maybe_unused]] const auto instance_root = jadapter::build_node(builder, entry.at("instance"));
    const oascpp::ParsedDocument instance = builder.finish();

    js::ValidationOptions validation_options;
    validation_options.pattern_matcher = js::make_std_regex_matcher();
    validation_options.format_checker = js::make_default_format_checker(js::is_valid_std_regex);
    validation_options.access_mode = access;
    const js::Validator validator(schema, validation_options);
    const oascpp::ValidationResult result =
        validator.validate(schema_ids.at(reference), instance.root());

    ++checks;
    std::string actual;
    if (result.ok() && result.complete()) {
      actual = "valid";
    } else if (result.first_error() != nullptr) {
      actual = std::string(oascpp::to_string(result.first_error_code()));
    } else {
      actual = "incomplete";
    }
    if (actual == expected) {
      std::cout << "PASS " << name << " (" << actual << ")\n";
      continue;
    }
    ++failures;
    std::cout << "FAIL " << name << ": expected " << expected << ", got " << actual << '\n';
    if (const oascpp::ValidationError* first = result.first_error(); first != nullptr) {
      std::cout << "     at " << first->instance_path.to_string() << ": " << first->message
                << '\n';
    }
  }

  for (const json& entry : cases.at("introspection")) {
    const std::string name = entry.at("name").get<std::string>();
    const js::SchemaId id = schema_ids.at(entry.at("schema").get<std::string>());
    bool passed = false;
    std::string detail;
    if (entry.contains("keyword")) {
      const std::string keyword = entry.at("keyword").get<std::string>();
      const bool present = schema.keyword_value(id, keyword).valid();
      passed = present == entry.at("present").get<bool>();
      detail = present ? "present" : "absent";
    } else if (entry.contains("property")) {
      const auto candidates =
          js::property_schemas(schema, id, entry.at("property").get<std::string>());
      passed = candidates.size() == entry.at("candidates").get<std::size_t>();
      detail = std::to_string(candidates.size()) + " candidate(s)";
    } else if (entry.contains("type")) {
      const auto hint = js::type_hint(schema, id);
      passed = (hint.possible_types & type_bit(entry.at("type").get<std::string>())) != 0;
      detail = "mask " + std::to_string(hint.possible_types);
    }
    ++checks;
    if (passed) {
      std::cout << "PASS " << name << " (" << detail << ")\n";
      continue;
    }
    ++failures;
    std::cout << "FAIL " << name << " (" << detail << ")\n";
  }

  std::cout << '\n' << (checks - failures) << "/" << checks << " checks passed\n";
  return failures == 0 ? 0 : 1;
}
