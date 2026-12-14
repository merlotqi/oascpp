#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <oascpp/document_builder.hpp>
#include <oascpp/schema/ecma_262_regex.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Compares the ECMA-262 linear-time engine against std::regex on the same schema, so the
// question "which matcher should the library default to" is answered by numbers on both
// the direct matching cost and the whole-validation cost. The std::regex baselines are the
// shapes the library already supports: make_std_regex_matcher() for the per-call hook and
// CompiledStdRegexTable for a precompiled table.

namespace {

using oascpp::DocumentBuilder;
using oascpp::schema::CompiledEcma262RegexTable;
using oascpp::schema::CompiledStdRegexTable;
using oascpp::schema::make_ecma_262_validation_options;
using oascpp::schema::make_std_regex_matcher;
using oascpp::schema::Schema;
using oascpp::schema::ValidationOptions;

void require(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "Benchmark setup check failed: %s\n", what);
    std::exit(1);
  }
}

DocumentBuilder::NodeId add_pattern_string(DocumentBuilder& b, std::string_view pattern) {
  const auto node = b.make_object();
  b.append_member(node, "type", b.make_string("string"));
  b.append_member(node, "pattern", b.make_string(pattern));
  return node;
}

oascpp::ParsedDocument build_regex_schema_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "type", b.make_string("object"));

  const auto props = b.make_object();
  b.append_member(props, "code", add_pattern_string(b, "^[A-Z]{3}-[0-9]{4}$"));
  b.append_member(props, "slug", add_pattern_string(b, "^[a-z0-9]+(?:-[a-z0-9]+)*$"));
  b.append_member(props, "phone", add_pattern_string(b, "^\\+[1-9][0-9]{7,14}$"));
  b.append_member(root, "properties", props);

  // One patternProperties entry, so the member-name path is measured next to the
  // string-keyword path instead of only one of the two.
  const auto pattern_props = b.make_object();
  const auto tag = b.make_object();
  b.append_member(tag, "type", b.make_string("integer"));
  b.append_member(pattern_props, "^x-[a-z]+$", tag);
  b.append_member(root, "patternProperties", pattern_props);

  const auto required = b.make_array();
  b.append(required, b.make_string("code"));
  b.append(required, b.make_string("slug"));
  b.append(required, b.make_string("phone"));
  b.append_member(root, "required", required);
  return b.finish();
}

oascpp::ParsedDocument build_regex_instance_doc() {
  DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "code", b.make_string("ORD-2026"));
  b.append_member(root, "slug", b.make_string("fast-hot-path-v1"));
  b.append_member(root, "phone", b.make_string("+14155550199"));
  b.append_member(root, "x-tag", b.make_integer(7));
  return b.finish();
}

std::string build_tail_failure(std::size_t size) { return std::string(size, 'a') + "!"; }

struct RegexFixtures {
  Schema schema;
  oascpp::ParsedDocument instance;
  std::vector<std::string> patterns;
  CompiledStdRegexTable std_table;
  CompiledEcma262RegexTable ecma_262_table;
  ValidationOptions std_uncompiled;
  ValidationOptions std_precompiled;
  ValidationOptions ecma_262_uncompiled;
  ValidationOptions ecma_262_precompiled;

  RegexFixtures() {
    auto compiled = Schema::compile(build_regex_schema_doc());
    require(compiled.has_value(), "compile regex schema");
    schema = std::move(compiled).value();
    instance = build_regex_instance_doc();

    for (const std::string_view pattern : schema.compiled().patterns()) {
      patterns.emplace_back(pattern);
    }
    std::vector<std::string_view> views;
    views.reserve(patterns.size());
    for (const std::string& pattern : patterns) {
      views.emplace_back(pattern);
    }

    std_table = CompiledStdRegexTable(views);
    ecma_262_table = CompiledEcma262RegexTable(views);
    std_uncompiled.pattern_matcher = make_std_regex_matcher();
    std_precompiled.pattern_matcher = make_std_regex_matcher(schema.compiled());
    ecma_262_uncompiled = make_ecma_262_validation_options();
    ecma_262_precompiled = make_ecma_262_validation_options(schema.compiled());

    require(schema.validate(instance.root(), std_precompiled).ok(), "std precompiled validate");
    require(schema.validate(instance.root(), ecma_262_uncompiled).ok(), "ECMA-262 per-call validate");
    require(schema.validate(instance.root(), ecma_262_precompiled).ok(), "ECMA-262 precompiled validate");
  }
};

const RegexFixtures& fixtures() {
  static const RegexFixtures value;
  return value;
}

void BM_Ecma262TableMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const std::string_view candidate = "ORD-2026";
  for (auto _ : state) {
    for (const std::string& pattern : f.patterns) {
      benchmark::DoNotOptimize(f.ecma_262_table.match(pattern, candidate));
    }
  }
}

void BM_Ecma262PerCallMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const auto matcher = oascpp::schema::make_ecma_262_regex_matcher();
  const std::string_view candidate = "ORD-2026";
  for (auto _ : state) {
    for (const std::string& pattern : f.patterns) {
      benchmark::DoNotOptimize(matcher(pattern, candidate));
    }
  }
}

void BM_StdTableMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const std::string_view candidate = "ORD-2026";
  for (auto _ : state) {
    for (const std::string& pattern : f.patterns) {
      benchmark::DoNotOptimize(f.std_table.match(pattern, candidate));
    }
  }
}

void BM_StdPerCallMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const auto matcher = make_std_regex_matcher();
  const std::string_view candidate = "ORD-2026";
  for (auto _ : state) {
    for (const std::string& pattern : f.patterns) {
      benchmark::DoNotOptimize(matcher(pattern, candidate));
    }
  }
}

template <typename Root, typename Options>
void validate_repeatedly(benchmark::State& state, const Schema& schema, const Root& root, const Options& options) {
  for (auto _ : state) {
    benchmark::DoNotOptimize(schema.validate(root, options));
  }
}

void BM_ValidateBuiltinPattern(benchmark::State& state) {
  const auto& f = fixtures();
  const ValidationOptions options;
  require(f.schema.validate(f.instance.root(), options).ok(), "builtin mixed pattern validation");
  validate_repeatedly(state, f.schema, f.instance.root(), options);
}

// Measure one full validation of an object with N distinct short patterns.
// Compile once outside the timed loop so lookup cost is visible on warm schemas.
void BM_ValidateBuiltinPatternFields(benchmark::State& state) {
  const auto count = state.range(0);
  DocumentBuilder schema_builder;
  const auto schema_root = schema_builder.make_object();
  const auto props = schema_builder.make_object();
  schema_builder.append_member(schema_root, "properties", props);
  DocumentBuilder instance_builder;
  const auto instance_root = instance_builder.make_object();
  for (int i = 0; i < count; ++i) {
    const std::string key = "field" + std::to_string(i);
    schema_builder.append_member(props, key, add_pattern_string(schema_builder, "^" + key + "$"));
    instance_builder.append_member(instance_root, key, instance_builder.make_string(key));
  }
  auto compiled = Schema::compile(schema_builder.finish());
  require(compiled.has_value(), "compile pattern fields");
  const auto instance = instance_builder.finish();
  const ValidationOptions options;
  require(compiled.value().validate(instance.root(), options).ok(), "validate pattern fields");
  validate_repeatedly(state, compiled.value(), instance.root(), options);
}

void BM_ValidateStdUncompiled(benchmark::State& state) {
  const auto& f = fixtures();
  validate_repeatedly(state, f.schema, f.instance.root(), f.std_uncompiled);
}

void BM_ValidateStdPrecompiled(benchmark::State& state) {
  const auto& f = fixtures();
  validate_repeatedly(state, f.schema, f.instance.root(), f.std_precompiled);
}

void BM_ValidateEcma262Uncompiled(benchmark::State& state) {
  const auto& f = fixtures();
  validate_repeatedly(state, f.schema, f.instance.root(), f.ecma_262_uncompiled);
}

void BM_ValidateEcma262Precompiled(benchmark::State& state) {
  const auto& f = fixtures();
  validate_repeatedly(state, f.schema, f.instance.root(), f.ecma_262_precompiled);
}

// Hostile patterns: a backtracking engine's cost follows the pattern and the subject, so
// these two shapes are where the engines differ by orders of magnitude rather than by a
// constant factor. Kept small for std::regex so the benchmark terminates.
void BM_Ecma262CatastrophicBacktracking(benchmark::State& state) {
  const std::vector<std::string_view> patterns = {"(a+)+$", "(a|aa)+$", "^(a*)*$"};
  const CompiledEcma262RegexTable table(patterns);
  const std::string candidate = build_tail_failure(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    for (const std::string_view pattern : patterns) {
      benchmark::DoNotOptimize(table.match(pattern, candidate));
    }
  }
}

void BM_StdCatastrophicBacktracking(benchmark::State& state) {
  const std::vector<std::string_view> patterns = {"(a+)+$", "(a|aa)+$"};
  const CompiledStdRegexTable table(patterns);
  const std::string candidate = build_tail_failure(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    for (const std::string_view pattern : patterns) {
      benchmark::DoNotOptimize(table.match(pattern, candidate));
    }
  }
}

void BM_Ecma262UnanchoredFailure(benchmark::State& state) {
  const std::vector<std::string_view> patterns = {"a+$"};
  const CompiledEcma262RegexTable table(patterns);
  const std::string candidate = build_tail_failure(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    benchmark::DoNotOptimize(table.match("a+$", candidate));
  }
}

void BM_StdUnanchoredFailure(benchmark::State& state) {
  const std::vector<std::string_view> patterns = {"a+$"};
  const CompiledStdRegexTable table(patterns);
  const std::string candidate = build_tail_failure(static_cast<std::size_t>(state.range(0)));
  for (auto _ : state) {
    benchmark::DoNotOptimize(table.match("a+$", candidate));
  }
}

}  // namespace

BENCHMARK(BM_Ecma262TableMatch);
BENCHMARK(BM_Ecma262PerCallMatch);
BENCHMARK(BM_StdTableMatch);
BENCHMARK(BM_StdPerCallMatch);
BENCHMARK(BM_ValidateBuiltinPattern);
BENCHMARK(BM_ValidateBuiltinPatternFields)->Arg(1)->Arg(32);
BENCHMARK(BM_ValidateStdUncompiled);
BENCHMARK(BM_ValidateStdPrecompiled);
BENCHMARK(BM_ValidateEcma262Uncompiled);
BENCHMARK(BM_ValidateEcma262Precompiled);
BENCHMARK(BM_Ecma262CatastrophicBacktracking)->Arg(1 << 10)->Arg(1 << 16);
BENCHMARK(BM_StdCatastrophicBacktracking)->Arg(8)->Arg(12)->Arg(16);
BENCHMARK(BM_Ecma262UnanchoredFailure)->Arg(1 << 12)->Arg(1 << 16);
BENCHMARK(BM_StdUnanchoredFailure)->Arg(1 << 12);
