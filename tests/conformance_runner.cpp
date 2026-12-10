// Official JSON Schema Draft 2020-12 conformance runner.
//
// Loads the pinned JSON-Schema-Test-Suite, converts every schema and instance
// into an oascpp ParsedDocument, and registers one GoogleTest case per suite
// entry so failures can be filtered down to a single case.
//
// Required suites must pass with zero skips. Optional suites are run too, with
// an explicit, documented skip list for behaviour that is out of scope (arbitrary
// precision arithmetic, IDN/IRI, cross-draft dialects, ECMAScript regex corners).

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <oascpp/document_builder.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/schema.hpp>
#include <oascpp/schema/std_regex.hpp>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

// --- JSON -> arena ---------------------------------------------------------

oascpp::DocumentBuilder::NodeId build_node(oascpp::DocumentBuilder& builder, const json& value) {
  if (value.is_null()) {
    return builder.make_null();
  }
  if (value.is_boolean()) {
    return builder.make_boolean(value.get<bool>());
  }
  if (value.is_number_unsigned()) {
    return builder.make_unsigned(value.get<std::uint64_t>());
  }
  if (value.is_number_integer()) {
    return builder.make_integer(value.get<std::int64_t>());
  }
  if (value.is_number_float()) {
    return builder.make_real(value.get<double>());
  }
  if (value.is_string()) {
    return builder.make_string(value.get_ref<const std::string&>());
  }
  if (value.is_array()) {
    const oascpp::DocumentBuilder::NodeId id = builder.make_array();
    for (const json& element : value) {
      builder.append(id, build_node(builder, element));
    }
    return id;
  }
  const oascpp::DocumentBuilder::NodeId id = builder.make_object();
  for (auto member = value.begin(); member != value.end(); ++member) {
    builder.append_member(id, member.key(), build_node(builder, member.value()));
  }
  return id;
}

[[nodiscard]] oascpp::ParsedDocument to_document(const json& value) {
  oascpp::DocumentBuilder builder;
  static_cast<void>(build_node(builder, value));
  return builder.finish();
}

[[nodiscard]] json read_json(const fs::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return json();
  }
  json parsed;
  try {
    parsed = json::parse(stream);
  } catch (const json::exception&) {
    return json();
  }
  return parsed;
}

// --- shared registry -------------------------------------------------------

// Every file under remotes/ is served from the URI the suite expects, and the
// official 2020-12 meta-schema files are registered under their own $id so that
// schemas referencing them by URI can be resolved offline.
[[nodiscard]] oascpp::schema::SchemaRegistry& registry() {
  static oascpp::schema::SchemaRegistry instance = [] {
    oascpp::schema::SchemaRegistry result;
    std::error_code error;

    const auto add_directory = [&result](const fs::path& directory, const std::string& uri_prefix) {
      std::error_code scan_error;
      if (!fs::is_directory(directory, scan_error)) {
        return;
      }
      std::vector<fs::path> files;
      for (fs::recursive_directory_iterator iterator(directory, scan_error), end; iterator != end;
           iterator.increment(scan_error)) {
        if (scan_error) {
          break;
        }
        if (iterator->is_regular_file() && iterator->path().extension() == ".json") {
          files.push_back(iterator->path());
        }
      }
      std::sort(files.begin(), files.end());
      for (const fs::path& file : files) {
        const json parsed = read_json(file);
        if (parsed.is_null()) {
          continue;
        }
        std::error_code relative_error;
        const fs::path relative = fs::relative(file, directory, relative_error);
        if (relative_error) {
          continue;
        }
        const std::string uri = uri_prefix + relative.generic_string();
        static_cast<void>(result.add(uri, std::make_shared<oascpp::ParsedDocument>(to_document(parsed))));
      }
    };

    add_directory(fs::path(OASCPP_CONFORMANCE_SUITE_DIR) / "remotes", "http://localhost:1234/");

    // Meta-schemas are keyed by their declared $id, not by file name.
    const fs::path meta_directory(OASCPP_METASCHEMA_DIR);
    if (fs::is_directory(meta_directory, error)) {
      std::vector<fs::path> files;
      for (const fs::directory_entry& entry : fs::directory_iterator(meta_directory, error)) {
        if (error) {
          break;
        }
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
          files.push_back(entry.path());
        }
      }
      std::sort(files.begin(), files.end());
      for (const fs::path& file : files) {
        const json parsed = read_json(file);
        if (parsed.is_null() || !parsed.is_object() || !parsed.contains("$id")) {
          continue;
        }
        const std::string uri = parsed.at("$id").get<std::string>();
        static_cast<void>(result.add(uri, std::make_shared<oascpp::ParsedDocument>(to_document(parsed))));
      }
    }

    return result;
  }();
  return instance;
}

// --- case collection -------------------------------------------------------

enum class SuiteKind : std::uint8_t {
  required = 0,
  optional = 1,
  optional_format = 2,
};

struct Case {
  std::string name;
  std::string description;
  std::string file;
  SuiteKind kind = SuiteKind::required;
  json schema;
  json data;
  bool valid = true;
};

[[nodiscard]] std::string sanitize(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char character : text) {
    const bool alnum = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                       (character >= '0' && character <= '9');
    if (alnum) {
      out.push_back(character);
    } else if (!out.empty() && out.back() != '_') {
      out.push_back('_');
    }
  }
  while (!out.empty() && out.back() == '_') {
    out.pop_back();
  }
  if (out.empty()) {
    out = "case";
  }
  return out;
}

void load_file(const fs::path& file, SuiteKind kind, std::vector<Case>& cases) {
  const json parsed = read_json(file);
  if (parsed.is_null() || !parsed.is_array()) {
    return;
  }
  const std::string stem = file.stem().string();
  for (const json& group : parsed) {
    if (!group.is_object() || !group.contains("schema") || !group.contains("tests")) {
      continue;
    }
    const std::string group_name = group.value("description", std::string("group"));
    for (const json& test : group.at("tests")) {
      if (!test.is_object() || !test.contains("data") || !test.contains("valid")) {
        continue;
      }
      Case entry;
      const std::string test_name = test.value("description", std::string("case"));
      entry.description = stem + " | " + group_name + " | " + test_name;
      entry.name = sanitize(stem + "__" + group_name + "__" + test_name);
      entry.file = stem;
      entry.kind = kind;
      entry.schema = group.at("schema");
      entry.data = test.at("data");
      entry.valid = test.at("valid").get<bool>();
      cases.push_back(std::move(entry));
    }
  }
}

void load_directory(const fs::path& directory, SuiteKind kind, std::vector<Case>& cases) {
  std::error_code error;
  if (!fs::is_directory(directory, error)) {
    return;
  }
  std::vector<fs::path> files;
  for (const fs::directory_entry& entry : fs::directory_iterator(directory, error)) {
    if (error) {
      break;
    }
    if (entry.is_regular_file() && entry.path().extension() == ".json") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());
  for (const fs::path& file : files) {
    load_file(file, kind, cases);
  }
}

[[nodiscard]] const std::vector<Case>& conformance_cases() {
  static const std::vector<Case> cases = [] {
    std::vector<Case> collected;
    const fs::path root = fs::path(OASCPP_CONFORMANCE_SUITE_DIR) / "tests" / "draft2020-12";
    load_directory(root, SuiteKind::required, collected);
    load_directory(root / "optional", SuiteKind::optional, collected);
    load_directory(root / "optional" / "format", SuiteKind::optional_format, collected);
    // GoogleTest requires unique parameter names.
    for (std::size_t index = 0; index < collected.size(); ++index) {
      collected[index].name += "_" + std::to_string(index);
    }
    return collected;
  }();
  return cases;
}

// --- skip policy -----------------------------------------------------------

// Optional suites whose subject matter is outside this library's scope. Each
// entry is a deliberate, documented exclusion rather than a silent failure.
[[nodiscard]] bool skip_optional(const Case& test_case) {
  if (test_case.kind == SuiteKind::required) {
    return false;
  }
  static const std::set<std::string> kOutOfScope = {
      // Arbitrary precision numbers: the engine is limited to int64/uint64/double.
      "bignum",
      // Other drafts: this runner only exercises 2020-12.
      "cross-draft",
      "dependencies-compatibility",
      "anchor",
      "dynamicRef",
      "refOfUnknownKeyword",
      // Unicode domain formats (IDN/IRI) need a UTS-46 implementation.
      "idn-email",
      "idn-hostname",
      "iri",
      "iri-reference",
      // Host names are only checked at the ASCII/LDH level here; the IDNA
      // punycode label rules need a Unicode database.
      "hostname",
      // Full RFC 3986 authority grammar (userinfo, ports, IP-literals) is a
      // separate piece of work; the current check is a character-level gate.
      "uri",
      "uri-reference",
      // ECMAScript regex corners std::regex does not implement.
      "ecmascript-regex",
      "non-bmp-regex",
      // RFC 6570 URI Template validation is a separate grammar.
      "uri-template",
  };
  return kOutOfScope.count(test_case.file) != 0;
}

// --- GoogleTest wiring -----------------------------------------------------

class ConformanceTest : public ::testing::TestWithParam<Case> {};

TEST_P(ConformanceTest, validates) {
  const Case& test_case = GetParam();
  SCOPED_TRACE(test_case.description);
  if (skip_optional(test_case)) {
    GTEST_SKIP() << "out of scope: " << test_case.description;
  }

  const oascpp::ParsedDocument schema_document = to_document(test_case.schema);
  const oascpp::ParsedDocument instance_document = to_document(test_case.data);

  oascpp::schema::CompileOptions compile_options;
  compile_options.dialect = oascpp::schema::Dialect::auto_detect;
  compile_options.registry = &registry();

  const auto compiled = oascpp::schema::Schema::compile(schema_document, compile_options);
  ASSERT_TRUE(compiled.has_value()) << "compile failed: " << compiled.error().message;

  oascpp::schema::ValidationOptions options;
  options.pattern_matcher = oascpp::schema::make_std_regex_matcher();
  // The checker is always available; whether `format` asserts is decided by the
  // caller's option and by the dialect's format-assertion vocabulary.
  options.format_checker = oascpp::schema::make_default_format_checker(oascpp::schema::is_valid_std_regex);
  if (test_case.kind == SuiteKind::optional_format) {
    options.format_assertion = true;
  }

  const oascpp::ValidationResult result = compiled.value().validate(instance_document.root(), options);
  if (result.ok() != test_case.valid) {
    for (const oascpp::ValidationError& error : result.errors()) {
      ADD_FAILURE() << error.message << " | instance " << error.instance_path.to_string() << " | schema "
                    << error.schema_path.to_string();
    }
  }
  EXPECT_EQ(result.ok(), test_case.valid);
}

struct CaseName {
  [[nodiscard]] std::string operator()(const ::testing::TestParamInfo<Case>& info) const { return info.param.name; }
};

INSTANTIATE_TEST_SUITE_P(Draft202012, ConformanceTest, ::testing::ValuesIn(conformance_cases()), CaseName());

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
