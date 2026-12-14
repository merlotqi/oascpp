#include <benchmark/benchmark.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <oascpp/document_builder.hpp>
#include <oascpp/schema/ecma_262_regex.hpp>
#include <oascpp/schema/presets.hpp>
#include <oascpp/schema/schema.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Standalone regex benchmark: the ECMA-262 linear-time engine against std::regex, split by
// the costs that decide a default matcher -- compile, match, and whole-schema validation --
// plus the two shapes where the engines differ in kind rather than degree: catastrophic
// backtracking and Unicode property classes. Rows name the engine, the compile strategy
// (table vs per-call) and the pattern count, so numbers from different rows stay comparable.

namespace {

std::atomic<bool> g_counting_allocs{false};
std::atomic<std::uint64_t> g_alloc_count{0};
std::atomic<std::uint64_t> g_alloc_bytes{0};

}  // namespace

void* operator new(std::size_t size) {
  if (g_counting_allocs.load(std::memory_order_relaxed)) {
    g_alloc_count.fetch_add(1, std::memory_order_relaxed);
    g_alloc_bytes.fetch_add(size, std::memory_order_relaxed);
  }
  void* p = std::malloc(size == 0 ? 1 : size);
  if (p == nullptr) {
    throw std::bad_alloc();
  }
  return p;
}

void operator delete(void* p) noexcept { std::free(p); }

void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

void require(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "Benchmark setup check failed: %s\n", what);
    std::exit(1);
  }
}

struct AllocScope {
  explicit AllocScope(benchmark::State& state) : state_(state) {
    g_alloc_count.store(0, std::memory_order_relaxed);
    g_alloc_bytes.store(0, std::memory_order_relaxed);
    g_counting_allocs.store(true, std::memory_order_relaxed);
  }
  AllocScope(const AllocScope&) = delete;
  AllocScope& operator=(const AllocScope&) = delete;
  ~AllocScope() {
    g_counting_allocs.store(false, std::memory_order_relaxed);
    const auto count = g_alloc_count.load(std::memory_order_relaxed);
    const auto bytes = g_alloc_bytes.load(std::memory_order_relaxed);
    const auto iterations = static_cast<double>(state_.iterations());
    state_.counters["allocs/op"] = static_cast<double>(count) / iterations;
    state_.counters["bytes/op"] = static_cast<double>(bytes) / iterations;
  }
  benchmark::State& state_;
};

// Allocation counters are process-wide, so a multithreaded row only reports the top-level
// benchmark counters and skips allocs/op instead of publishing a number that means nothing.
template <typename Body>
void run_counted(benchmark::State& state, Body&& body) {
  std::optional<AllocScope> scope;
  if (state.threads() == 1) {
    scope.emplace(state);
  }
  for (auto _ : state) {
    body();
  }
  if (scope.has_value()) {
    scope.reset();
  }
}

std::uint32_t add_string_schema(oascpp::DocumentBuilder& b, const char* pattern) {
  const auto node = b.make_object();
  b.append_member(node, "type", b.make_string("string"));
  b.append_member(node, "pattern", b.make_string(pattern));
  return node;
}

// One schema holds the ASCII patterns, one the Unicode property classes. The ASCII schema is
// the validation fixture; the Unicode schema exists because std::regex cannot express
// \p{...} at all, so it can only be measured on the ECMA-262 engine.
oascpp::ParsedDocument build_ascii_schema_doc() {
  oascpp::DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "type", b.make_string("object"));

  const auto props = b.make_object();
  b.append_member(props, "code", add_string_schema(b, "^[A-Z]{3}-[0-9]{4}$"));
  b.append_member(props, "slug", add_string_schema(b, "^[a-z0-9]+(?:-[a-z0-9]+)*$"));
  b.append_member(props, "phone", add_string_schema(b, "^\\+[1-9][0-9]{7,14}$"));
  b.append_member(root, "properties", props);

  const auto pattern_props = b.make_object();
  const auto tag = b.make_object();
  b.append_member(tag, "type", b.make_string("integer"));
  b.append_member(pattern_props, "^x-[a-z]+$", tag);
  b.append_member(root, "patternProperties", pattern_props);

  const auto required = b.make_array();
  b.append(required, b.make_string("code"));
  b.append(required, b.make_string("slug"));
  b.append(required, b.make_string("phone"));
  b.append(required, b.make_string("x-tag"));
  b.append_member(root, "required", required);
  b.append_member(root, "additionalProperties", b.make_boolean(false));
  return b.finish();
}

oascpp::ParsedDocument build_ascii_instance_doc() {
  oascpp::DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "code", b.make_string("ORD-2026"));
  b.append_member(root, "slug", b.make_string("fast-hot-path-v1"));
  b.append_member(root, "phone", b.make_string("+14155550199"));
  b.append_member(root, "x-tag", b.make_integer(7));
  return b.finish();
}

oascpp::ParsedDocument build_unicode_schema_doc() {
  oascpp::DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "type", b.make_string("object"));

  const auto props = b.make_object();
  b.append_member(props, "name", add_string_schema(b, "^\\p{L}[\\p{L} ]*$"));
  b.append_member(props, "digits", add_string_schema(b, "^\\p{Nd}+$"));
  b.append_member(props, "capital", add_string_schema(b, "^\\p{Lu}\\p{Ll}*$"));
  b.append_member(root, "properties", props);

  const auto required = b.make_array();
  b.append(required, b.make_string("name"));
  b.append(required, b.make_string("digits"));
  b.append(required, b.make_string("capital"));
  b.append_member(root, "required", required);
  b.append_member(root, "additionalProperties", b.make_boolean(false));
  return b.finish();
}

oascpp::ParsedDocument build_unicode_instance_doc() {
  oascpp::DocumentBuilder b;
  const auto root = b.make_object();
  b.append_member(root, "name", b.make_string("\xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC"));
  b.append_member(root, "digits", b.make_string("\xD9\xA1\xD9\xA2\xD9\xA3"));
  b.append_member(root, "capital", b.make_string("\xCE\x91\xCE\xB8\xCE\xAE\xCE\xBD\xCE\xB1"));
  return b.finish();
}

std::vector<std::string_view> views(const std::vector<std::string>& patterns) {
  std::vector<std::string_view> out;
  out.reserve(patterns.size());
  for (const auto& pattern : patterns) {
    out.emplace_back(pattern);
  }
  return out;
}

struct RegexFixtures {
  oascpp::schema::Schema ascii_schema;
  oascpp::ParsedDocument ascii_instance;
  oascpp::schema::Schema unicode_schema;
  oascpp::ParsedDocument unicode_instance;
  std::vector<std::string> ascii_patterns;
  std::vector<std::string> unicode_patterns;
  std::optional<oascpp::schema::CompiledEcma262RegexTable> ecma_262_ascii;
  std::optional<oascpp::schema::CompiledStdRegexTable> std_ascii;
  std::optional<oascpp::schema::CompiledEcma262RegexTable> ecma_262_unicode;
  oascpp::schema::ValidationOptions std_uncompiled;
  oascpp::schema::ValidationOptions std_precompiled;
  oascpp::schema::ValidationOptions ecma_262_uncompiled;
  oascpp::schema::ValidationOptions ecma_262_precompiled;
  oascpp::schema::ValidationOptions ecma_262_unicode_precompiled;

  RegexFixtures() {
    auto ascii_res = oascpp::schema::Schema::compile(build_ascii_schema_doc());
    require(ascii_res.has_value(), "compile ascii regex schema");
    ascii_schema = std::move(ascii_res).value();
    ascii_instance = build_ascii_instance_doc();

    ecma_262_uncompiled = oascpp::schema::make_ecma_262_validation_options();
    require(ascii_schema.validate(ascii_instance.root(), ecma_262_uncompiled).ok(),
            "validate ascii instance with the ECMA-262 engine");

    std_uncompiled.pattern_matcher = oascpp::schema::make_std_regex_matcher();
    std_precompiled.pattern_matcher = oascpp::schema::make_std_regex_matcher(ascii_schema.compiled());
    ecma_262_precompiled = oascpp::schema::make_ecma_262_validation_options(ascii_schema.compiled());
    require(ascii_schema.validate(ascii_instance.root(), std_uncompiled).ok(),
            "validate ascii instance with std::regex, per call");
    require(ascii_schema.validate(ascii_instance.root(), std_precompiled).ok(),
            "validate ascii instance with std::regex, precompiled");

    for (const auto pattern : ascii_schema.compiled().patterns()) {
      ascii_patterns.emplace_back(pattern);
    }
    ecma_262_ascii.emplace(ascii_schema.compiled());
    std_ascii.emplace(ascii_schema.compiled());
    require(ecma_262_ascii->size() == ascii_patterns.size(), "ECMA-262 ascii table size");
    require(std_ascii->size() == ascii_patterns.size(), "std ascii table size");

    auto unicode_res = oascpp::schema::Schema::compile(build_unicode_schema_doc());
    require(unicode_res.has_value(), "compile unicode regex schema");
    unicode_schema = std::move(unicode_res).value();
    unicode_instance = build_unicode_instance_doc();
    ecma_262_unicode_precompiled = oascpp::schema::make_ecma_262_validation_options(unicode_schema.compiled());
    require(unicode_schema.validate(unicode_instance.root(), ecma_262_unicode_precompiled).ok(),
            "validate unicode instance with the ECMA-262 engine");

    for (const auto pattern : unicode_schema.compiled().patterns()) {
      unicode_patterns.emplace_back(pattern);
    }
    ecma_262_unicode.emplace(unicode_schema.compiled());
    require(ecma_262_unicode->size() == unicode_patterns.size(), "ECMA-262 unicode table size");
  }
};

const RegexFixtures& fixtures() {
  static const RegexFixtures f;
  return f;
}

// --- compile cost ------------------------------------------------------------------

void BM_Ecma262CompileTable(benchmark::State& state) {
  const auto& f = fixtures();
  const auto pattern_views = views(f.ascii_patterns);
  run_counted(state, [&] {
    oascpp::schema::CompiledEcma262RegexTable table(pattern_views);
    benchmark::DoNotOptimize(table.size());
  });
}

void BM_StdCompileTable(benchmark::State& state) {
  const auto& f = fixtures();
  const auto pattern_views = views(f.ascii_patterns);
  run_counted(state, [&] {
    oascpp::schema::CompiledStdRegexTable table(pattern_views);
    benchmark::DoNotOptimize(table.size());
  });
}

void BM_Ecma262PerCallCompileAndMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const std::string_view pattern = f.ascii_patterns[0];
  const std::string_view candidate = "ORD-2026";
  run_counted(state, [&] {
    const auto matcher = oascpp::schema::make_ecma_262_regex_matcher();
    benchmark::DoNotOptimize(matcher(pattern, candidate));
  });
}

void BM_StdPerCallCompileAndMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const std::string_view pattern = f.ascii_patterns[0];
  const std::string_view candidate = "ORD-2026";
  run_counted(state, [&] {
    const auto matcher = oascpp::schema::make_std_regex_matcher();
    benchmark::DoNotOptimize(matcher(pattern, candidate));
  });
}

// --- match cost --------------------------------------------------------------------

void BM_Ecma262TableMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const auto& table = *f.ecma_262_ascii;
  for (auto _ : state) {
    std::size_t hits = 0;
    for (const auto& pattern : f.ascii_patterns) {
      hits += table.match(pattern, "ORD-2026") ? 1u : 0u;
    }
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel(std::to_string(f.ascii_patterns.size()) + " patterns");
}

void BM_StdTableMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const auto& table = *f.std_ascii;
  for (auto _ : state) {
    std::size_t hits = 0;
    for (const auto& pattern : f.ascii_patterns) {
      hits += table.match(pattern, "ORD-2026") ? 1u : 0u;
    }
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel(std::to_string(f.ascii_patterns.size()) + " patterns");
}

void BM_Ecma262UnicodePropertyMatch(benchmark::State& state) {
  const auto& f = fixtures();
  const auto& table = *f.ecma_262_unicode;
  for (auto _ : state) {
    std::size_t hits = 0;
    hits += table.match(f.unicode_patterns[0], "\xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC") ? 1u
                                                                                                                   : 0u;
    hits += table.match(f.unicode_patterns[1], "\xD9\xA1\xD9\xA2\xD9\xA3") ? 1u : 0u;
    hits += table.match(f.unicode_patterns[2], "\xCE\x91\xCE\xB8\xCE\xAE\xCE\xBD\xCE\xB1") ? 1u : 0u;
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel("\\p{L}, \\p{Nd}, \\p{Lu}\\p{Ll}* on matching input");
}

void BM_Ecma262UnicodePropertyReject(benchmark::State& state) {
  const auto& f = fixtures();
  const auto& table = *f.ecma_262_unicode;
  for (auto _ : state) {
    std::size_t hits = 0;
    hits += table.match(f.unicode_patterns[0], "abc123") ? 1u : 0u;
    hits += table.match(f.unicode_patterns[1], "abc123") ? 1u : 0u;
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel("property class rejects ASCII input");
}

// Byte-wise class as the control row: this is what std::regex users write today for the
// same validation, and what the property tables are being paid for.
void BM_Ecma262ByteClassMatch(benchmark::State& state) {
  static const std::vector<std::string_view> k_patterns{"^[A-Za-z][A-Za-z ]*$", "^[0-9]+$", "^[A-Z][a-z]*$"};
  const oascpp::schema::CompiledEcma262RegexTable table(k_patterns);
  for (auto _ : state) {
    std::size_t hits = 0;
    hits += table.match(k_patterns[0], "\xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC") ? 1u : 0u;
    hits += table.match(k_patterns[1], "\xD9\xA1\xD9\xA2\xD9\xA3") ? 1u : 0u;
    hits += table.match(k_patterns[2], "\xCE\x91\xCE\xB8\xCE\xAE\xCE\xBD\xCE\xB1") ? 1u : 0u;
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel("ASCII classes on the same input");
}

void BM_StdByteClassMatch(benchmark::State& state) {
  static const std::vector<std::string_view> k_patterns{"^[A-Za-z][A-Za-z ]*$", "^[0-9]+$", "^[A-Z][a-z]*$"};
  const oascpp::schema::CompiledStdRegexTable table(k_patterns);
  for (auto _ : state) {
    std::size_t hits = 0;
    hits += table.match(k_patterns[0], "\xCE\x95\xCE\xBB\xCE\xBB\xCE\xB7\xCE\xBD\xCE\xB9\xCE\xBA\xCE\xAC") ? 1u : 0u;
    hits += table.match(k_patterns[1], "\xD9\xA1\xD9\xA2\xD9\xA3") ? 1u : 0u;
    hits += table.match(k_patterns[2], "\xCE\x91\xCE\xB8\xCE\xAE\xCE\xBD\xCE\xB1") ? 1u : 0u;
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel("ASCII classes on the same input");
}

// --- whole-schema validation -------------------------------------------------------

void BM_ValidateStdUncompiled(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.ascii_instance.root();
  run_counted(state, [&] { benchmark::DoNotOptimize(f.ascii_schema.validate(root, f.std_uncompiled)); });
}

void BM_ValidateStdPrecompiled(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.ascii_instance.root();
  run_counted(state, [&] { benchmark::DoNotOptimize(f.ascii_schema.validate(root, f.std_precompiled)); });
}

void BM_ValidateEcma262Uncompiled(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.ascii_instance.root();
  run_counted(state, [&] { benchmark::DoNotOptimize(f.ascii_schema.validate(root, f.ecma_262_uncompiled)); });
}

void BM_ValidateEcma262Precompiled(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.ascii_instance.root();
  run_counted(state, [&] { benchmark::DoNotOptimize(f.ascii_schema.validate(root, f.ecma_262_precompiled)); });
}

void BM_ValidateEcma262UnicodePrecompiled(benchmark::State& state) {
  const auto& f = fixtures();
  const auto root = f.unicode_instance.root();
  run_counted(state, [&] { benchmark::DoNotOptimize(f.unicode_schema.validate(root, f.ecma_262_unicode_precompiled)); });
}

struct ThreadedRegistrar {
  ThreadedRegistrar() {
    for (int threads : {1, 2, 4, 8}) {
      benchmark::RegisterBenchmark("BM_ValidateStdPrecompiledThreads", BM_ValidateStdPrecompiled)
          ->Threads(threads)
          ->Arg(threads);
      benchmark::RegisterBenchmark("BM_ValidateEcma262PrecompiledThreads", BM_ValidateEcma262Precompiled)
          ->Threads(threads)
          ->Arg(threads);
    }
  }
};

const ThreadedRegistrar g_threaded_registrar;

// --- pathological patterns ---------------------------------------------------------

// Fair comparison: identical patterns, identical input, both engines stop at the same size
// because std::regex does not survive larger inputs.
const std::vector<std::string> k_fair_patterns{"(a+)+$", "(a|aa)+$"};

void BM_Ecma262CatastrophicFair(benchmark::State& state) {
  const std::string candidate(static_cast<std::size_t>(state.range(0)), 'a');
  const std::string input = candidate + "!";
  const oascpp::schema::CompiledEcma262RegexTable table(views(k_fair_patterns));
  for (auto _ : state) {
    std::size_t hits = 0;
    for (const auto& pattern : k_fair_patterns) {
      hits += table.match(pattern, input) ? 1u : 0u;
    }
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel(std::to_string(k_fair_patterns.size()) + " patterns");
}

void BM_StdCatastrophicFair(benchmark::State& state) {
  const std::string candidate(static_cast<std::size_t>(state.range(0)), 'a');
  const std::string input = candidate + "!";
  const oascpp::schema::CompiledStdRegexTable table(views(k_fair_patterns));
  for (auto _ : state) {
    std::size_t hits = 0;
    for (const auto& pattern : k_fair_patterns) {
      hits += table.match(pattern, input) ? 1u : 0u;
    }
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel(std::to_string(k_fair_patterns.size()) + " patterns");
}

// Harsh set: patterns that make a backtracking engine explode, including nested nullable
// stars. std::regex cannot be run on these at all, so only the ECMA-262 engine is measured.
const std::vector<std::string> k_harsh_patterns{"(a+)+$", "(a|aa)+$", "^(a*)*$", "^(a|aa)*$"};

void BM_Ecma262CatastrophicHarsh(benchmark::State& state) {
  const std::string candidate(static_cast<std::size_t>(state.range(0)), 'a');
  const std::string input = candidate + "!";
  const oascpp::schema::CompiledEcma262RegexTable table(views(k_harsh_patterns));
  for (auto _ : state) {
    std::size_t hits = 0;
    for (const auto& pattern : k_harsh_patterns) {
      hits += table.match(pattern, input) ? 1u : 0u;
    }
    benchmark::DoNotOptimize(hits);
  }
  state.SetLabel(std::to_string(k_harsh_patterns.size()) + " patterns, no std::regex baseline");
}

// --- unanchored search -------------------------------------------------------------

void BM_Ecma262UnanchoredFailure(benchmark::State& state) {
  const std::string candidate(static_cast<std::size_t>(state.range(0)), 'a');
  const std::string input = candidate + "!";
  const oascpp::schema::CompiledEcma262RegexTable table(std::vector<std::string_view>{"a+$"});
  for (auto _ : state) {
    benchmark::DoNotOptimize(table.match("a+$", input));
  }
}

void BM_StdUnanchoredFailure(benchmark::State& state) {
  const std::string candidate(static_cast<std::size_t>(state.range(0)), 'a');
  const std::string input = candidate + "!";
  const oascpp::schema::CompiledStdRegexTable table(std::vector<std::string_view>{"a+$"});
  for (auto _ : state) {
    benchmark::DoNotOptimize(table.match("a+$", input));
  }
}

}  // namespace

BENCHMARK(BM_Ecma262CompileTable);
BENCHMARK(BM_StdCompileTable);
BENCHMARK(BM_Ecma262PerCallCompileAndMatch);
BENCHMARK(BM_StdPerCallCompileAndMatch);
BENCHMARK(BM_Ecma262TableMatch);
BENCHMARK(BM_StdTableMatch);
BENCHMARK(BM_Ecma262UnicodePropertyMatch);
BENCHMARK(BM_Ecma262UnicodePropertyReject);
BENCHMARK(BM_Ecma262ByteClassMatch);
BENCHMARK(BM_StdByteClassMatch);
BENCHMARK(BM_ValidateStdUncompiled);
BENCHMARK(BM_ValidateStdPrecompiled);
BENCHMARK(BM_ValidateEcma262Uncompiled);
BENCHMARK(BM_ValidateEcma262Precompiled);
BENCHMARK(BM_ValidateEcma262UnicodePrecompiled);
BENCHMARK(BM_Ecma262CatastrophicFair)->Arg(8)->Arg(12)->Arg(16)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_StdCatastrophicFair)->Arg(8)->Arg(12)->Arg(16)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_Ecma262CatastrophicHarsh)->Arg(1024)->Arg(8192)->Arg(65536)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_Ecma262UnanchoredFailure)->Arg(4096)->Arg(16384)->Arg(65536)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_StdUnanchoredFailure)->Arg(2048)->Arg(4096)->Unit(benchmark::kMicrosecond);
