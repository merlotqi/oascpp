// Example: a frontend request for a linear algebra operation.
//
// A client posts plain JSON arrays: a 3x3 matrix in row-major order, a 3D
// translation vector, and a batch of 3D points. Inside the service the
// request struct stores Eigen fixed-size values, so the binding layer decodes
// the arrays directly into Eigen::Matrix3d, Eigen::Vector3d and
// std::vector<Eigen::Vector3d>. The endpoint then applies the affine transform
// with Eigen and prints the computed points.
//
// Usage: oascpp_example_request_linear_algebra <openapi.json> <data-dir>

#include <Eigen/Dense>
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/binding/ext/eigen.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/value.hpp>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace jadapter = oascpp::adapters::nlohmann_json;

// The C++ model uses Eigen for matrices and vectors. Its JSON wire shape is
// described by components.schemas.TransformRequest: nested arrays for Mat3,
// a flat array for Vec3, and an array of Vec3 for points.
struct TransformRequest {
  Eigen::Matrix3d matrix = Eigen::Matrix3d::Identity();
  Eigen::Vector3d translation = Eigen::Vector3d::Zero();
  std::vector<Eigen::Vector3d> points;
};

OASCPP_STATIC_BIND(TransformRequest, oascpp::static_field("matrix", &TransformRequest::matrix),
                   oascpp::static_field("translation", &TransformRequest::translation),
                   oascpp::static_field("points", &TransformRequest::points));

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

std::string format_scalar(double value) {
  std::ostringstream stream;
  stream << std::setprecision(6) << value;
  return stream.str();
}

std::string format_point(const Eigen::Vector3d& point) {
  return "[" + format_scalar(point.x()) + ", " + format_scalar(point.y()) + ", " + format_scalar(point.z()) + "]";
}

void print_transformed_points(const TransformRequest& request) {
  std::cout << "     determinant = " << format_scalar(request.matrix.determinant()) << '\n';
  for (const Eigen::Vector3d& point : request.points) {
    const Eigen::Vector3d transformed = request.matrix * point + request.translation;
    std::cout << "     " << format_point(point) << " -> " << format_point(transformed) << '\n';
  }
}

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_request_linear_algebra <openapi.json> <data-dir>\n";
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

  // Resolve the operation and its JSON request body once. The frontend sends
  // arrays, and Target::decode<TransformRequest>() turns them into Eigen values.
  auto operation = api->operation("transformPoints");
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
    const bool expect_invalid = starts_with(name, "invalid-");
    if (!expect_valid && !expect_invalid) {
      return report("input must start with valid or invalid-: " + path.filename().string());
    }

    const std::string text = read_file(path, error);
    if (text.empty()) {
      return report(error);
    }
    auto payload = jadapter::try_parse(text);
    if (!payload) {
      return report(path.filename().string() + ": " + payload.error().message);
    }

    auto decoded = target->decode<TransformRequest>(payload->root());
    std::cout << name << ": ";
    if (expect_valid) {
      if (!decoded) {
        ++failures;
        std::cout << "FAIL (expected valid)\n  " << decoded.error().summary(1) << '\n';
        continue;
      }
      std::cout << "PASS (decoded JSON arrays into Eigen)\n";
      print_transformed_points(*decoded);
      continue;
    }

    if (decoded) {
      ++failures;
      std::cout << "FAIL (expected invalid)\n";
    } else if (decoded.error().status() == oascpp::ValidationStatus::invalid) {
      std::cout << "PASS (invalid)\n  " << decoded.error().summary(1) << '\n';
    } else {
      ++failures;
      std::cout << "FAIL (expected invalid, got " << oascpp::to_string(decoded.error().status()) << ")\n";
    }
  }

  std::cout << '\n' << (inputs.size() - failures) << "/" << inputs.size() << " inputs passed\n";
  return failures == 0 ? 0 : 1;
}
