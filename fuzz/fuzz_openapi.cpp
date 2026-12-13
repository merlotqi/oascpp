/**
 * @file fuzz_openapi.cpp
 * @brief libFuzzer harness for the OpenAPI 3.0 / 3.1 / 3.2 document compiler.
 *
 * Input bytes are parsed as JSON and compiled as an OpenAPI description. A
 * successful compile must be internally consistent, so the harness asserts that
 * every operation it recorded is reachable through the public lookups, then
 * resolves and exercises each response target. Compile failures are the expected
 * outcome for most inputs and are not errors.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/document_builder.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <string_view>
#include <utility>

namespace {

const oascpp::ParsedDocument& instance() {
  static const oascpp::ParsedDocument document = [] {
    oascpp::DocumentBuilder builder;
    const auto root = builder.make_object();
    builder.append_member(root, "id", builder.make_integer(1));
    builder.append_member(root, "name", builder.make_string("fuzz"));
    builder.append_member(root, "active", builder.make_boolean(true));
    return builder.finish();
  }();
  return document;
}

// "200" -> 200, "2XX" -> 200, "default" -> 599: any status the compiler
// recorded must resolve back through the same precedence rules it advertises.
int status_of(const std::string& key) {
  if (key == "default") {
    return 599;
  }
  const int status = std::atoi(key.c_str());
  return status >= 100 && status <= 599 ? status : 200;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string_view text(reinterpret_cast<const char*>(data), size);

  auto parsed = oascpp::adapters::nlohmann_json::try_parse(text);
  if (!parsed) {
    return 0;
  }

  auto document = oascpp::openapi::Document::compile(std::move(*parsed));
  if (!document) {
    return 0;
  }

  for (const oascpp::openapi::Operation& operation : document->operations()) {
    auto view = document->operation(operation.method, operation.path_template);
    if (!view) {
      std::abort();
    }
    if (!operation.operation_id.empty() && !document->operation(operation.operation_id)) {
      std::abort();
    }

    // Resolving a target is the only path that compiles nothing but borrows
    // heavily from the AST, so touch every variant.
    static_cast<void>(view->request_body("application/json"));
    static_cast<void>(view->request_item("application/json"));

    for (const oascpp::openapi::Response& response : operation.responses) {
      const int status = status_of(response.status);
      auto target = view->response(status);
      if (target) {
        static_cast<void>(target->validate(instance().root()));
      }
      static_cast<void>(view->response_item(status, "application/json"));
    }
  }
  return 0;
}
