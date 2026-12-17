// Example: theme colors decoded into colorcpp types and used with colorcpp.
//
// `ThemeRequest` stores its colors as colorcpp::core::rgba8_t and rgbf_t. The
// binding extension decodes each field from either a CSS Color 4 string
// (hex, named colors, rgb(), hsl(), oklch(), ...) or an array of channel
// values. After binding, the endpoint uses colorcpp's blend, conversion, and
// accessibility helpers to inspect the palette.
//
// Usage: oascpp_example_colorcpp_theme <openapi.json> <data-dir>

#include <algorithm>
#include <colorcpp/colorcpp.hpp>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/binding/ext/colorcpp.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/error.hpp>
#include <oascpp/value.hpp>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace jadapter = oascpp::adapters::nlohmann_json;

struct ThemeRequest {
  colorcpp::core::rgba8_t background;
  colorcpp::core::rgba8_t accent;
  std::vector<colorcpp::core::rgba8_t> palette;
  std::optional<colorcpp::core::rgbf_t> glow;
};

OASCPP_STATIC_BIND(ThemeRequest, oascpp::static_field("background", &ThemeRequest::background),
                   oascpp::static_field("accent", &ThemeRequest::accent),
                   oascpp::static_field("palette", &ThemeRequest::palette),
                   oascpp::static_field("glow", &ThemeRequest::glow));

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

int report(const std::string& message) {
  std::cerr << "error: " << message << '\n';
  return 1;
}

bool starts_with(std::string_view text, std::string_view prefix) {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

std::string format_rgb(const colorcpp::core::rgba8_t& color) {
  std::ostringstream stream;
  stream << '#' << std::hex << std::uppercase << std::setfill('0');
  stream << std::setw(2) << static_cast<int>(color.r()) << std::setw(2) << static_cast<int>(color.g()) << std::setw(2)
         << static_cast<int>(color.b()) << std::setw(2) << static_cast<int>(color.a());
  return stream.str();
}

void print_theme(const ThemeRequest& theme) {
  std::cout << "     background " << format_rgb(theme.background) << ", accent " << format_rgb(theme.accent) << '\n';
  std::cout << "     palette (" << theme.palette.size() << "):";
  for (const colorcpp::core::rgba8_t& color : theme.palette) {
    std::cout << ' ' << format_rgb(color);
  }
  std::cout << '\n';
  if (theme.glow.has_value()) {
    std::cout << "     glow (" << theme.glow->r() << ", " << theme.glow->g() << ", " << theme.glow->b() << ")\n";
  }

  const colorcpp::core::rgba8_t blended = colorcpp::operations::blend::blend(
      theme.background, theme.accent, colorcpp::operations::blend::blend_mode::multiply);
  const colorcpp::core::hsl_float_t accent_hsl =
      colorcpp::operations::conversion::color_cast<colorcpp::core::hsl_float_t>(theme.accent);
  const float contrast = colorcpp::algorithms::accessibility::contrast_ratio(theme.background, theme.accent);

  std::cout << "     multiply blend " << format_rgb(blended) << ", accent HSL (" << accent_hsl.h() << ", "
            << accent_hsl.s() << ", " << accent_hsl.l() << "), WCAG contrast " << contrast << '\n';
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_colorcpp_theme <openapi.json> <data-dir>\n";
    return 2;
  }

  const std::filesystem::path document_path = argv[1];
  const std::filesystem::path data_dir = argv[2];

  std::string error;
  const std::string document_text = read_file(document_path, error);
  if (document_text.empty()) {
    return report(error);
  }

  auto api = jadapter::load_openapi(document_text);
  if (!api) {
    return report("load openapi document: " + api.error().message);
  }
  std::cout << "loaded OpenAPI " << api->openapi_version() << " from " << document_path.filename().string() << "\n\n";

  auto operation = api->operation("applyTheme");
  if (!operation) {
    return report("resolve operation: " + operation.error().message);
  }
  auto target = operation->request_body("application/json");
  if (!target) {
    return report("resolve request body: " + target.error().message);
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

  std::size_t failures = 0;
  for (const std::filesystem::path& path : inputs) {
    const std::string name = path.stem().string();
    const bool expect_valid = starts_with(name, "valid");
    const bool expect_schema_error = starts_with(name, "invalid-schema-");
    const bool expect_binding_error = starts_with(name, "invalid-binding-");
    if (!expect_valid && !expect_schema_error && !expect_binding_error) {
      return report("input must start with valid, invalid-schema-, or invalid-binding-: " + path.filename().string());
    }

    const std::string text = read_file(path, error);
    if (text.empty()) {
      return report(error);
    }
    auto payload = jadapter::try_parse(text);
    if (!payload) {
      return report(path.filename().string() + ": " + payload.error().message);
    }

    const auto decoded = target->decode<ThemeRequest>(payload->root());
    std::cout << name << ": ";
    if (expect_valid) {
      if (!decoded) {
        ++failures;
        std::cout << "FAIL (expected valid)\n  " << decoded.error().summary(1) << '\n';
        continue;
      }
      std::cout << "PASS (decoded colors with colorcpp)\n";
      print_theme(decoded.value());
      continue;
    }

    if (decoded) {
      ++failures;
      std::cout << "FAIL (expected " << (expect_schema_error ? "schema rejection" : "binding rejection") << ")\n";
      continue;
    }
    const std::error_code actual = decoded.error().first_error_code();
    if (expect_schema_error) {
      if (actual != oascpp::schema::SchemaError::type_mismatch) {
        ++failures;
        std::cout << "FAIL (expected type_mismatch, got " << actual.message() << ")\n";
        continue;
      }
      std::cout << "PASS (schema rejected the wrong palette type)\n  " << decoded.error().summary(1) << '\n';
    } else {
      if (actual != oascpp::CoreError::invalid_value) {
        ++failures;
        std::cout << "FAIL (expected invalid_value, got " << actual.message() << ")\n";
        continue;
      }
      std::cout << "PASS (color decoder rejected the input)\n  " << decoded.error().summary(1) << '\n';
    }
  }

  std::cout << '\n' << (inputs.size() - failures) << "/" << inputs.size() << " inputs passed\n";
  return failures == 0 ? 0 : 1;
}
