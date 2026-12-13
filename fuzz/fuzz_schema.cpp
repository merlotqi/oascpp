/**
 * @file fuzz_schema.cpp
 * @brief libFuzzer harness for the JSON Schema compile-then-validate pipeline.
 *
 * Input bytes are parsed as JSON, compiled as a schema with the dialect detected
 * from the document, and then used to validate a small fixed set of instances.
 * The contract under test is that no input can crash, read out of bounds, hang
 * past the configured limits, or leave the compiler in a state that makes
 * validation disagree with itself.
 *
 * Pattern and format assertions are intentionally left at their defaults: the
 * core ships no matcher, and <regex> on hostile patterns is a denial-of-service
 * surface of its own rather than a memory-safety one.
 */

#include <cstddef>
#include <cstdint>
#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/document_builder.hpp>
#include <oascpp/schema/schema.hpp>
#include <string_view>
#include <utility>

namespace {

// One fixed instance per JSON shape, built once. Validating several shapes
// against every fuzzed schema reaches more keyword combinations per input than
// validating a single one.
const oascpp::ParsedDocument& instances() {
  static const oascpp::ParsedDocument document = [] {
    oascpp::DocumentBuilder builder;
    const auto root = builder.make_object();

    builder.append_member(root, "null", builder.make_null());
    builder.append_member(root, "boolean", builder.make_boolean(true));

    const auto numbers = builder.make_array();
    builder.append(numbers, builder.make_integer(0));
    builder.append(numbers, builder.make_integer(-1));
    builder.append(numbers, builder.make_real(0.5));
    builder.append_member(root, "numbers", numbers);

    const auto strings = builder.make_array();
    builder.append(strings, builder.make_string(""));
    builder.append(strings, builder.make_string("a/b~c"));
    builder.append_member(root, "strings", strings);

    const auto nested = builder.make_object();
    builder.append_member(nested, "a", builder.make_integer(1));
    builder.append_member(root, "nested", nested);

    return builder.finish();
  }();
  return document;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string_view text(reinterpret_cast<const char*>(data), size);

  auto parsed = oascpp::adapters::nlohmann_json::try_parse(text);
  if (!parsed) {
    return 0;
  }

  oascpp::schema::CompileOptions options;
  // auto_detect exercises the $schema / dialect detection path; documents
  // without a marker fall back to 2020-12.
  options.dialect = oascpp::schema::Dialect::auto_detect;

  auto compiled = oascpp::schema::Schema::compile(std::move(*parsed), options);
  if (!compiled) {
    return 0;
  }
  const oascpp::schema::Schema& schema = compiled.value();

  // The schema document itself is valid JSON, so it is always a usable instance.
  static_cast<void>(schema.validate(schema.root()));

  for (const oascpp::ValueView member : instances().root()) {
    static_cast<void>(schema.validate(member));
  }

  // evaluate() takes the same pass plus the annotation log, which walks code the
  // flag-mode path skips.
  static_cast<void>(schema.evaluate(schema.root()));
  return 0;
}
