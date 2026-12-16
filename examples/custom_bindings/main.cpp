// Example: custom bindings decoders for value types that are not structs.
//
// `ThemeRequest` mixes four custom value types with ordinary fields. Every type
// has a compile-time BindingValueCodec, so the request can be decoded without a
// runtime registry; the example also registers runtime overrides:
//
//   RgbColor         compile-time BindingValueCodec<RgbColor> (#RRGGBB);
//   BrightnessRange  compile-time BindingValueCodec<BrightnessRange> and a
//                    runtime bind_inline_codec() override;
//   Mat2             compile-time BindingValueCodec<Mat2> and a runtime
//                    bind_fixed_matrix() override choosing flat column-major;
//   FirmwareVersion  compile-time BindingValueCodec<FirmwareVersion> and a
//                    runtime bind_custom() override returning Result<T>.
//
// `Bindings::verify<ThemeRequest>()` checks the struct fields and the fixed
// matrix element type before any request is served. `OASCPP_STATIC_BIND` binds
// the struct fields for the registry-free path. Valid inputs must decode to the
// same value through both paths.
//
// Usage: oascpp_example_custom_bindings <openapi.json> <data-dir>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/binding.hpp>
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
using oascpp::Bindings;
using oascpp::Error;
using oascpp::Result;
using oascpp::ValueView;

namespace custom_bindings_example {

namespace detail {

inline int hex_value(char ch) noexcept {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f') {
    return ch - 'a' + 10;
  }
  if (ch >= 'A' && ch <= 'F') {
    return ch - 'A' + 10;
  }
  return -1;
}

}  // namespace detail

struct RgbColor {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
};

bool operator==(const RgbColor& lhs, const RgbColor& rhs) noexcept {
  return lhs.red == rhs.red && lhs.green == rhs.green && lhs.blue == rhs.blue;
}

struct BrightnessRange {
  double low = 0.0;
  double high = 1.0;
};

bool operator==(const BrightnessRange& lhs, const BrightnessRange& rhs) noexcept {
  return lhs.low == rhs.low && lhs.high == rhs.high;
}

struct Mat2 {
  // Row-major: m00, m01, m10, m11. The JSON input is flat column-major; the
  // fixed-matrix decoder normalises the input before calling this callback.
  std::array<double, 4> coefficients{};
};

bool operator==(const Mat2& lhs, const Mat2& rhs) noexcept {
  return lhs.coefficients == rhs.coefficients;
}

struct FirmwareVersion {
  int major = 0;
  int minor = 0;
  int patch = 0;
};

bool operator==(const FirmwareVersion& lhs, const FirmwareVersion& rhs) noexcept {
  return lhs.major == rhs.major && lhs.minor == rhs.minor && lhs.patch == rhs.patch;
}

struct ThemeRequest {
  std::string device_id;
  RgbColor accent;
  BrightnessRange brightness;
  std::optional<Mat2> orientation;
  std::optional<FirmwareVersion> firmware;
};

bool operator==(const ThemeRequest& lhs, const ThemeRequest& rhs) {
  return lhs.device_id == rhs.device_id && lhs.accent == rhs.accent && lhs.brightness == rhs.brightness &&
         lhs.orientation == rhs.orientation && lhs.firmware == rhs.firmware;
}

struct BrightnessRangeCodec {
  template <class Decoder>
  bool decode(Decoder& decoder, ValueView input, BrightnessRange& output) const {
    const bool ok = oascpp::decode_fixed_array<double, 2>(
        decoder, input, output, [](const std::array<double, 2>& values, BrightnessRange& target) {
          target.low = values[0];
          target.high = values[1];
        });
    if (!ok) {
      return false;
    }
    if (output.low > output.high) {
      return decoder.context().report(oascpp::CoreError::invalid_value,
                                      "brightness low must not exceed high", input, "[low, high]");
    }
    return true;
  }
};

Result<FirmwareVersion> parse_firmware_text(std::string_view text) {
  std::array<int, 3> parts{};
  std::size_t cursor = 0;
  for (std::size_t index = 0; index < parts.size(); ++index) {
    if (index > 0) {
      if (cursor >= text.size() || text[cursor] != '.') {
        return Error{oascpp::CoreError::invalid_value, "firmware version must use major.minor.patch"};
      }
      ++cursor;
    }
    const std::size_t separator = text.find('.', cursor);
    const std::size_t stop = separator == std::string_view::npos ? text.size() : separator;
    if (stop == cursor) {
      return Error{oascpp::CoreError::invalid_value, "firmware version components must not be empty"};
    }
    int value = 0;
    for (std::size_t pos = cursor; pos < stop; ++pos) {
      const char ch = text[pos];
      if (ch < '0' || ch > '9') {
        return Error{oascpp::CoreError::invalid_value, "firmware version components must be decimal integers"};
      }
      const int digit = ch - '0';
      if (value > (std::numeric_limits<int>::max() - digit) / 10) {
        return Error{oascpp::CoreError::invalid_value, "firmware version component is too large"};
      }
      value = value * 10 + digit;
    }
    parts[index] = value;
    cursor = stop;
  }
  if (cursor != text.size()) {
    return Error{oascpp::CoreError::invalid_value, "firmware version has too many components"};
  }
  return FirmwareVersion{parts[0], parts[1], parts[2]};
}

}  // namespace custom_bindings_example

namespace oascpp {

template <>
struct BindingValueCodec<custom_bindings_example::RgbColor> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, custom_bindings_example::RgbColor& output) {
    std::string text;
    if (!decoder.template decode<std::string>(input, text)) {
      return false;
    }
    if (text.size() != 7 || text[0] != '#') {
      return decoder.context().report(CoreError::invalid_value, "color must use the #RRGGBB form", input,
                                      "#RRGGBB");
    }
    const int red_high = custom_bindings_example::detail::hex_value(text[1]);
    const int red_low = custom_bindings_example::detail::hex_value(text[2]);
    const int green_high = custom_bindings_example::detail::hex_value(text[3]);
    const int green_low = custom_bindings_example::detail::hex_value(text[4]);
    const int blue_high = custom_bindings_example::detail::hex_value(text[5]);
    const int blue_low = custom_bindings_example::detail::hex_value(text[6]);
    if (red_high < 0 || red_low < 0 || green_high < 0 || green_low < 0 || blue_high < 0 || blue_low < 0) {
      return decoder.context().report(CoreError::invalid_value, "color digits must be hexadecimal", input,
                                      "#RRGGBB");
    }
    output = custom_bindings_example::RgbColor{static_cast<std::uint8_t>(red_high * 16 + red_low),
                                               static_cast<std::uint8_t>(green_high * 16 + green_low),
                                               static_cast<std::uint8_t>(blue_high * 16 + blue_low)};
    return true;
  }
};

template <>
struct BindingValueCodec<custom_bindings_example::BrightnessRange> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, custom_bindings_example::BrightnessRange& output) {
    return custom_bindings_example::BrightnessRangeCodec{}.decode(decoder, input, output);
  }
};

template <>
struct BindingValueCodec<custom_bindings_example::Mat2> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, custom_bindings_example::Mat2& output) {
    return decode_fixed_matrix<double, 2, 2>(
        decoder, FixedMatrixEncoding::flat_column_major, input, output,
        [](const std::array<double, 4>& values, custom_bindings_example::Mat2& target) {
          target.coefficients = values;
        });
  }
};

template <>
struct BindingValueCodec<custom_bindings_example::FirmwareVersion> {
  static constexpr bool enabled = true;
  static constexpr bool needs_child_schema = false;

  template <class Decoder>
  static bool decode(Decoder& decoder, ValueView input, custom_bindings_example::FirmwareVersion& output) {
    std::string text;
    if (!decoder.template decode<std::string>(input, text)) {
      return false;
    }
    auto parsed = custom_bindings_example::parse_firmware_text(text);
    if (!parsed) {
      return decoder.context().report(parsed.error().code, parsed.error().message, input);
    }
    output = parsed.value();
    return true;
  }
};

}  // namespace oascpp

namespace custom_bindings_example {

Result<FirmwareVersion> parse_firmware(ValueView input) {
  if (!input.is_string()) {
    return Error{oascpp::CoreError::invalid_value, "firmware version must be a string"};
  }
  return parse_firmware_text(input.as_string());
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

std::string format_color(const RgbColor& color) {
  std::ostringstream stream;
  stream << '#' << std::hex << std::uppercase << std::setfill('0');
  stream << std::setw(2) << static_cast<int>(color.red) << std::setw(2) << static_cast<int>(color.green)
         << std::setw(2) << static_cast<int>(color.blue);
  return stream.str();
}

void print_theme(const ThemeRequest& theme) {
  std::cout << "     device " << theme.device_id << ", accent " << format_color(theme.accent)
            << ", brightness [" << theme.brightness.low << ", " << theme.brightness.high << "]\n";
  if (theme.orientation.has_value()) {
    const std::array<double, 4>& matrix = theme.orientation->coefficients;
    std::cout << "     2x2 orientation (row-major) = [" << matrix[0] << ", " << matrix[1] << "; "
              << matrix[2] << ", " << matrix[3] << "]\n";
  }
  if (theme.firmware.has_value()) {
    std::cout << "     firmware " << theme.firmware->major << '.' << theme.firmware->minor << '.'
              << theme.firmware->patch << '\n';
  }
}

}  // namespace custom_bindings_example

OASCPP_STATIC_BIND(custom_bindings_example::ThemeRequest,
                   oascpp::static_field("deviceId", &custom_bindings_example::ThemeRequest::device_id),
                   oascpp::static_field("accent", &custom_bindings_example::ThemeRequest::accent),
                   oascpp::static_field("brightness", &custom_bindings_example::ThemeRequest::brightness),
                   oascpp::static_field("orientation", &custom_bindings_example::ThemeRequest::orientation),
                   oascpp::static_field("firmware", &custom_bindings_example::ThemeRequest::firmware));

namespace {

using namespace custom_bindings_example;

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_custom_bindings <openapi.json> <data-dir>\n";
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
  std::cout << "loaded OpenAPI " << api->openapi_version() << " from "
            << document_path.filename().string() << "\n\n";

  auto operation = api->operation("configureTheme");
  if (!operation) {
    return report("resolve operation: " + operation.error().message);
  }
  auto target = operation->request_body("application/json");
  if (!target) {
    return report("resolve request body: " + target.error().message);
  }

  // Assemble one runtime registry. All four value types also have compile-time
  // BindingValueCodec specialisations; the runtime registrations below override
  // them for this registry so the same request can be decoded both ways.
  Bindings bindings;
  auto bound = bindings.bind<ThemeRequest>(
      oascpp::field("deviceId", &ThemeRequest::device_id),
      oascpp::field("accent", &ThemeRequest::accent),
      oascpp::field("brightness", &ThemeRequest::brightness),
      oascpp::field("orientation", &ThemeRequest::orientation),
      oascpp::field("firmware", &ThemeRequest::firmware));
  if (!bound) {
    return report("register ThemeRequest: " + bound.error().message);
  }
  auto inline_bound = bindings.bind_inline_codec<BrightnessRange>(BrightnessRangeCodec{});
  if (!inline_bound) {
    return report("register BrightnessRange: " + inline_bound.error().message);
  }
  auto matrix_bound = bindings.bind_fixed_matrix<Mat2, double, 2, 2>(
      oascpp::FixedMatrixEncoding::flat_column_major,
      [](const std::array<double, 4>& values, Mat2& output) { output.coefficients = values; });
  if (!matrix_bound) {
    return report("register Mat2: " + matrix_bound.error().message);
  }
  auto firmware_bound = bindings.bind_custom<FirmwareVersion>(parse_firmware);
  if (!firmware_bound) {
    return report("register FirmwareVersion: " + firmware_bound.error().message);
  }

  auto verified = bindings.verify<ThemeRequest>();
  if (!verified) {
    return report("verify ThemeRequest: " + verified.error().message);
  }
  std::cout << "verified ThemeRequest with compile-time and runtime custom decoders\n\n";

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
      return report("input must start with valid, invalid-schema-, or invalid-binding-: " +
                    path.filename().string());
    }

    const std::string text = read_file(path, error);
    if (text.empty()) {
      return report(error);
    }
    auto payload = jadapter::try_parse(text);
    if (!payload) {
      return report(path.filename().string() + ": " + payload.error().message);
    }

    // One path uses the runtime registry and its overrides; the other uses
    // OASCPP_STATIC_BIND and the compile-time BindingValueCodec specialisations.
    auto decoded = target->decode<ThemeRequest>(payload->root(), bindings);
    auto static_decoded = target->decode<ThemeRequest>(payload->root());
    std::cout << name << ": ";
    if (expect_valid) {
      if (!decoded) {
        ++failures;
        std::cout << "FAIL (runtime decode rejected a valid input)\n  " << decoded.error().summary(1) << '\n';
        continue;
      }
      if (!static_decoded) {
        ++failures;
        std::cout << "FAIL (compile-time decode rejected a valid input)\n  "
                  << static_decoded.error().summary(1) << '\n';
        continue;
      }
      if (!(static_decoded.value() == decoded.value())) {
        ++failures;
        std::cout << "FAIL (compile-time and runtime decoders disagreed)\n";
        continue;
      }
      std::cout << "PASS (decoded through static and runtime custom bindings)\n";
      print_theme(decoded.value());
      continue;
    }

    if (decoded || static_decoded) {
      ++failures;
      std::cout << "FAIL (expected " << (expect_schema_error ? "schema rejection" : "binding rejection")
                << ")\n";
      continue;
    }
    const std::error_code actual = decoded.error().first_error_code();
    if (actual != static_decoded.error().first_error_code()) {
      ++failures;
      std::cout << "FAIL (static and runtime decoders reported different errors)\n";
      continue;
    }
    if (expect_schema_error) {
      if (actual != oascpp::schema::SchemaError::string_pattern) {
        ++failures;
        std::cout << "FAIL (expected string_pattern, got " << actual.message() << ")\n";
        continue;
      }
      std::cout << "PASS (schema rejected the accent pattern)\n  " << decoded.error().summary(1) << '\n';
    } else {
      if (actual != oascpp::CoreError::invalid_value) {
        ++failures;
        std::cout << "FAIL (expected invalid_value, got " << actual.message() << ")\n";
        continue;
      }
      std::cout << "PASS (binding rejected the firmware string)\n  " << decoded.error().summary(1) << '\n';
    }
  }

  std::cout << '\n' << (inputs.size() - failures) << "/" << inputs.size() << " inputs passed\n";
  return failures == 0 ? 0 : 1;
}
