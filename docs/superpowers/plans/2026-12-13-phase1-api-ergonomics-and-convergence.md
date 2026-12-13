# Phase 1: API Ergonomics and Convergence Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Converge the public `oascpp` API onto resolve-once/reuse-many `openapi::Target` handles, document-level default options with strict presets, unified `Result<T>`/`DecodeResult<T>` ergonomics, three-state `ValidationStatus` with rich human-readable diagnostics, startup `Bindings::verify<T>()` + unified field/variant descriptors, and one-step adapter loaders — while preserving C++17 compatibility, zero `<regex>` in core `liboascpp.a`, `-fno-rtti` compatibility for static bindings, and 0 heap allocations on validation/decode hot paths.

**Architecture:** Replace the 30 combinatorial `Document::validate_*` / `Document::decode_*` overloads with lightweight value handles (`openapi::OperationView` and `openapi::Target`) that resolve a `SchemaId` + default `AccessMode` once and borrow pre-configured per-direction `ValidationOptions` on `Document` by const reference (0 copies, 0 allocations). Enrich `ValidationResult` with `ValidationStatus` (`valid` / `invalid` / `incomplete`), cold-path `keyword`/`expected`/`actual` population, and `to_string()`/`summary()`. Unify `Result<T>` and `DecodeResult<T>` pointer/monadic accessors, unify `field()`/`variant_case()` across dynamic and static bindings, add `Bindings::verify<T>()`, and expose `load_schema()`/`load_openapi()` on the JSON and YAML adapters.

**Tech Stack:** C++17, CMake + Ninja, GoogleTest (`oascpp_tests` + `oascpp_conformance_tests`), Google Benchmark (`oascpp_benchmarks`), optional `nlohmann/json` and `yaml-cpp` adapters.

---

## File Structure

- **Modify:** `include/oascpp/error.hpp` — add `ValidationStatus`, `ValidationResult::status()`, `ValidationError::keyword`, `ValidationError::to_string()`, `ValidationResult::summary(max_errors)`.
- **Modify:** `src/core/error.cpp` — implement `status()`, `ValidationError::to_string()`, `ValidationResult::summary()`.
- **Modify:** `src/schema/detail/validation_run.hpp` — add cold-path `add(record_errors, code, message, expected, actual)` overload.
- **Modify:** `src/schema/detail/validator_helpers.cpp` — populate `ValidationError::keyword` in `ValidationRun::add(...)` and implement the `expected`/`actual` overload.
- **Modify:** `src/schema/validator.cpp`, `src/schema/detail/validator_number_string_array.cpp`, `src/schema/detail/validator_object.cpp` — populate `expected` and `actual` on cold failure branches (`type_mismatch`, numeric bounds, string length, array size, object property count, missing `required`).
- **Modify:** `include/oascpp/result.hpp` — add `operator->`, `operator*`, `value_or`, and `map` to `Result<T>`.
- **Modify:** `include/oascpp/binding/types.hpp` — replace throwing `std::get` in `DecodeResult<T>` with `assert` + `std::get_if`, add `operator->`, `operator*`, `error()`, `value_or`, `map`; make `field()` and `variant_case()` `constexpr` literal descriptors usable in both runtime `Bindings` and `OASCPP_STATIC_*` (keeping `static_field` / `static_variant_case` as `constexpr` aliases).
- **Modify:** `include/oascpp/binding/detail/traits.hpp` — update `is_variant_case` / `is_static_variant_case` traits for unified `VariantCase<Alt>`.
- **Modify:** `include/oascpp/binding/bindings.hpp` — store owned internal field/case copies on registration, add `[[nodiscard]]` on `bind*`, and add `[[nodiscard]] Result<void> verify<T>() const`.
- **Modify:** `include/oascpp/binding/static_binding.hpp` — accept unified `FieldDescriptor` (`BoundField` / `StaticField` alias) and `VariantCase` (`StaticVariantCase` alias).
- **Create:** `include/oascpp/schema/presets.hpp` — opt-in header-only `make_strict_validation_options()` (wires `make_std_regex_matcher()`, `make_default_format_checker(is_valid_std_regex)`, and `format_assertion = true` without pulling `<regex>` into `validator.hpp` or `liboascpp.a`).
- **Modify:** `include/oascpp/schema/formats.hpp` — add `make_format_validation_options()` preset (format checker + `format_assertion = true`, `<regex>`-free).
- **Create:** `include/oascpp/openapi/target.hpp` — define `openapi::Target` and `openapi::OperationView`.
- **Modify:** `include/oascpp/openapi/document.hpp`, `include/oascpp/openapi/openapi.hpp`, `src/openapi/document.cpp`, `src/openapi/compiler.cpp` — store default `ValidationOptions` (pre-materialized for `none`/`request`/`response` so hot paths borrow `const ValidationOptions&` without copying `std::function`) and default `DecodeOptions` on `Document`; expose `Document::schema_target(name)` and `Document::operation(...)`; remove the 30 combinatorial `validate_*`/`decode_*` overloads.
- **Modify:** `include/oascpp/adapters/nlohmann_json.hpp`, `include/oascpp/adapters/yaml_cpp.hpp` — add `load_schema(...)` and `load_openapi(...)`.
- **Modify:** `tests/test_error.cpp`, `tests/test_result.cpp`, `tests/test_binding.cpp`, `tests/test_static_binding.cpp`, `tests/test_formats_regex.cpp`, `tests/test_nlohmann_json.cpp`, `tests/test_yaml_cpp.cpp`, `tests/test_openapi_document.cpp`, `tests/test_openapi_3_2.cpp`, `benchmarks/bench_validate_decode.cpp`, `examples/user_registration/main.cpp`, `README.md` — add unit tests for every new capability and migrate all OpenAPI validation/decode call sites to `Target` / `OperationView`.

---

### Task 1: Three-State `ValidationStatus` and Rich Human-Readable Diagnostics

**Files:**
- Modify: `include/oascpp/error.hpp`
- Modify: `src/core/error.cpp`
- Modify: `src/schema/detail/validation_run.hpp`
- Modify: `src/schema/detail/validator_helpers.cpp`
- Modify: `src/schema/validator.cpp`
- Modify: `src/schema/detail/validator_number_string_array.cpp`
- Modify: `src/schema/detail/validator_object.cpp`
- Test: `tests/test_error.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_error.cpp`**

Append to `tests/test_error.cpp` (adding `#include <oascpp/schema/schema.hpp>` and `#include "json_dsl.hpp"` at top):

```cpp
TEST(Oascpp, validation_result_reports_three_state_status) {
  oascpp::ValidationResult res;
  EXPECT_EQ(res.status(), oascpp::ValidationStatus::valid);
  EXPECT_EQ(oascpp::to_string(res.status()), std::string_view("valid"));
  EXPECT_EQ(res.summary(), std::string("valid"));

  res.mark_incomplete();
  EXPECT_FALSE(res.ok());
  EXPECT_EQ(res.status(), oascpp::ValidationStatus::incomplete);
  EXPECT_EQ(oascpp::to_string(res.status()), std::string_view("incomplete"));
  EXPECT_NE(res.summary().find("incomplete"), std::string::npos);

  // An actual error overrides incomplete -> invalid.
  oascpp::ValidationError err;
  err.code = oascpp::ErrorCode::numeric_minimum;
  err.keyword = "minimum";
  err.instance_path.push_key("age");
  err.message = "value is below the minimum";
  err.expected = ">= 18";
  err.actual = "12";
  res.add_error(std::move(err));

  EXPECT_EQ(res.status(), oascpp::ValidationStatus::invalid);
  EXPECT_EQ(oascpp::to_string(res.status()), std::string_view("invalid"));
  EXPECT_EQ(res.first_error()->to_string(),
            std::string("/age: [minimum] value is below the minimum (expected >= 18, got 12)"));
  EXPECT_EQ(res.summary(), std::string("/age: [minimum] value is below the minimum (expected >= 18, got 12)"));
}

TEST(Oascpp, validator_populates_keyword_expected_and_actual_on_failures) {
  using oascpp_test::Json;
  using oascpp_test::make_document;

  const auto schema = oascpp::schema::Schema::compile(make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"age", Json::object({{"type", "integer"}, {"minimum", 18}})},
           {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]+$"}})},
       })},
      {"required", Json::array({"age", "email"})},
  })));
  ASSERT_TRUE(schema.has_value());

  // Missing pattern_matcher with otherwise valid data -> incomplete, not invalid.
  const auto incomplete_doc = make_document(Json::object({{"age", 20}, {"email", "a@b.c"}, {"code", "ABC"}}));
  const oascpp::ValidationResult inc = schema.value().validate(incomplete_doc.root());
  EXPECT_EQ(inc.status(), oascpp::ValidationStatus::incomplete);
  EXPECT_FALSE(inc.ok());

  // Invalid age and missing required email -> invalid with populated keyword/expected/actual.
  const auto bad_doc = make_document(Json::object({{"age", 12}}));
  const oascpp::ValidationResult bad = schema.value().validate(bad_doc.root());
  EXPECT_EQ(bad.status(), oascpp::ValidationStatus::invalid);
  ASSERT_EQ(bad.error_count(), std::size_t{2});

  bool saw_min = false;
  bool saw_req = false;
  for (const oascpp::ValidationError& e : bad.errors()) {
    if (e.code == oascpp::ErrorCode::numeric_minimum) {
      saw_min = true;
      EXPECT_EQ(e.keyword, "minimum");
      EXPECT_EQ(e.expected, ">= 18");
      EXPECT_EQ(e.actual, "12");
    } else if (e.code == oascpp::ErrorCode::object_required) {
      saw_req = true;
      EXPECT_EQ(e.keyword, "required");
      EXPECT_EQ(e.instance_path.to_string(), "/email");
      EXPECT_EQ(e.expected, "present");
      EXPECT_EQ(e.actual, "missing");
    }
  }
  EXPECT_TRUE(saw_min);
  EXPECT_TRUE(saw_req);
}
```

- [ ] **Step 2: Run test to verify compilation fails**

Run: `cmake --build build --target oascpp_tests`
Expected: FAIL (`ValidationStatus`, `status()`, `keyword`, `to_string()`, `summary()` not declared).

- [ ] **Step 3: Implement `ValidationStatus`, `ValidationError::keyword`/`to_string()`, `ValidationResult::status()`/`summary()`, and cold-path validator population**

In `include/oascpp/error.hpp`:
```cpp
/** @brief Three-state outcome distinguishing genuine failures from skipped assertions. */
enum class ValidationStatus : std::uint8_t {
  valid = 0,
  invalid = 1,
  incomplete = 2,
};

[[nodiscard]] constexpr std::string_view to_string(ValidationStatus status) noexcept {
  switch (status) {
    case ValidationStatus::valid:
      return "valid";
    case ValidationStatus::invalid:
      return "invalid";
    case ValidationStatus::incomplete:
      return "incomplete";
  }
  return "unknown";
}
```
Update `ValidationError` and `ValidationResult` in `include/oascpp/error.hpp`:
```cpp
struct ValidationError {
  ErrorCode code = ErrorCode::none;
  std::string keyword;
  ErrorPath instance_path;
  ErrorPath schema_path;
  std::string message;
  std::string expected;
  std::string actual;

  /** @brief Renders one human-readable line: `/path: [keyword] message (expected X, got Y)`. */
  [[nodiscard]] std::string to_string() const;
};
```
Add to `ValidationResult`:
```cpp
  [[nodiscard]] ValidationStatus status() const noexcept;
  /** @brief Human-readable multi-line diagnostic summary, capped at @p max_errors lines. */
  [[nodiscard]] std::string summary(std::size_t max_errors = 5) const;
```

In `src/core/error.cpp`:
```cpp
std::string ValidationError::to_string() const {
  std::string out = instance_path.empty() ? std::string("/") : instance_path.to_string();
  out.append(": ");
  if (!keyword.empty()) {
    out.push_back('[');
    out.append(keyword);
    out.append("] ");
  }
  if (!message.empty()) {
    out.append(message);
  } else {
    out.append(oascpp::to_string(code));
  }
  if (!expected.empty() && !actual.empty()) {
    out.append(" (expected ");
    out.append(expected);
    out.append(", got ");
    out.append(actual);
    out.push_back(')');
  } else if (!expected.empty()) {
    out.append(" (expected ");
    out.append(expected);
    out.push_back(')');
  } else if (!actual.empty()) {
    out.append(" (got ");
    out.append(actual);
    out.push_back(')');
  }
  return out;
}

ValidationStatus ValidationResult::status() const noexcept {
  if (!valid_) {
    return ValidationStatus::invalid;
  }
  if (!complete_) {
    return ValidationStatus::incomplete;
  }
  return ValidationStatus::valid;
}

std::string ValidationResult::summary(std::size_t max_errors) const {
  switch (status()) {
    case ValidationStatus::valid:
      return "valid";
    case ValidationStatus::incomplete:
      return "incomplete (missing pattern_matcher or format_checker)";
    case ValidationStatus::invalid:
      break;
  }
  if (errors_.empty() || max_errors == 0) {
    return "invalid";
  }
  const std::size_t limit = errors_.size() < max_errors ? errors_.size() : max_errors;
  std::string out;
  for (std::size_t i = 0; i < limit; ++i) {
    if (i > 0) {
      out.push_back('\n');
    }
    out.append(errors_[i].to_string());
  }
  if (errors_.size() > limit) {
    out.append("\n... and ");
    out.append(std::to_string(errors_.size() - limit));
    out.append(" more error(s)");
  }
  return out;
}
```

In `src/schema/detail/validation_run.hpp`:
```cpp
  void add(bool record_errors, ErrorCode code, const char* message, std::string expected = {},
           std::string actual = {});
```
In `src/schema/detail/validator_helpers.cpp`:
- Add a cold helper `std::string format_number(NumberView n)` using `std::to_string` for integers and `std::snprintf(buf, sizeof(buf), "%.17g", n.as_real)` (`#include <cstdio>`) for reals, and `std::string format_type_mask(std::uint8_t types)` joining matched type names with `" | "`.
- In `ValidationRun::add`: set `error.keyword = std::string(keyword);` when `!keyword.empty()`, and move `expected` / `actual` into `error.expected` / `error.actual`.
- Guard string formatting on failure branches in `validator.cpp` (`type_mismatch`), `validator_number_string_array.cpp` (`minimum`, `maximum`, `exclusiveMinimum`, `exclusiveMaximum`, `multipleOf`, `minLength`, `maxLength`, `minItems`, `maxItems`), and `validator_object.cpp` (`minProperties`, `maxProperties`, `required`) with `if (record_errors)` so speculative `anyOf`/`oneOf`/`not`/`if` checks allocate **nothing** even when branches fail!

- [ ] **Step 4: Run tests to verify they pass**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: 100% tests passed (including `oascpp_conformance_tests`).

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/error.hpp src/core/error.cpp src/schema/detail/validation_run.hpp src/schema/detail/validator_helpers.cpp src/schema/validator.cpp src/schema/detail/validator_number_string_array.cpp src/schema/detail/validator_object.cpp tests/test_error.cpp
git commit -m "feat(error): add three-state ValidationStatus and rich human-readable diagnostics"
```

---

### Task 2: Unify `Result<T>` and `DecodeResult<T>` Ergonomics

**Files:**
- Modify: `include/oascpp/result.hpp`
- Modify: `include/oascpp/binding/types.hpp`
- Test: `tests/test_result.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_result.cpp`**

Add tests in `tests/test_result.cpp` (including `#include <oascpp/binding/types.hpp>`):

```cpp
struct Box {
  int count = 0;
};

TEST(Oascpp, result_supports_pointer_dereference_value_or_and_map) {
  oascpp::Result<Box> ok = Box{7};
  EXPECT_EQ(ok->count, 7);
  EXPECT_EQ((*ok).count, 7);
  EXPECT_EQ(ok.value_or(Box{99}).count, 7);

  const auto doubled = ok.map([](const Box& b) { return b.count * 2; });
  ASSERT_TRUE(doubled.has_value());
  EXPECT_EQ(*doubled, 14);

  const oascpp::Result<Box> err = oascpp::Error{oascpp::ErrorCode::invalid_value, "bad"};
  EXPECT_EQ(err.value_or(Box{99}).count, 99);
  const auto mapped_err = err.map([](const Box& b) { return b.count * 2; });
  EXPECT_FALSE(mapped_err.has_value());
  EXPECT_EQ(mapped_err.error().code, oascpp::ErrorCode::invalid_value);
}

TEST(Oascpp, decode_result_matches_result_ergonomics) {
  auto ok = oascpp::DecodeResult<Box>::from_value(Box{11});
  EXPECT_TRUE(ok.has_value());
  EXPECT_EQ(ok->count, 11);
  EXPECT_EQ((*ok).count, 11);
  EXPECT_EQ(ok.value_or(Box{0}).count, 11);

  const auto mapped = ok.map([](const Box& b) { return b.count + 1; });
  ASSERT_TRUE(mapped.has_value());
  EXPECT_EQ(*mapped, 12);

  oascpp::ValidationResult vr;
  vr.add(oascpp::ErrorCode::missing_field);
  auto fail = oascpp::DecodeResult<Box>::from_diagnostics(std::move(vr));
  EXPECT_FALSE(fail.has_value());
  EXPECT_EQ(fail.error().first_error_code(), oascpp::ErrorCode::missing_field);
  EXPECT_EQ(fail.diagnostics().first_error_code(), oascpp::ErrorCode::missing_field);
  EXPECT_EQ(fail.value_or(Box{42}).count, 42);

  const auto mapped_fail = fail.map([](const Box& b) { return b.count + 1; });
  EXPECT_FALSE(mapped_fail.has_value());
  EXPECT_EQ(mapped_fail.error().first_error_code(), oascpp::ErrorCode::missing_field);
}
```

- [ ] **Step 2: Run test to verify compilation fails**

Run: `cmake --build build --target oascpp_tests`
Expected: FAIL (`operator->`, `operator*`, `value_or`, `map`, `DecodeResult::error()` not defined).

- [ ] **Step 3: Implement unified accessors on `Result<T>` and `DecodeResult<T>`**

In `include/oascpp/result.hpp`, use `assert(has_value())` + `*std::get_if<0>(&storage_)` (avoiding throwing `std::get`) and add:
```cpp
  [[nodiscard]] T* operator->() noexcept {
    assert(has_value());
    return std::get_if<0>(&storage_);
  }

  [[nodiscard]] const T* operator->() const noexcept {
    assert(has_value());
    return std::get_if<0>(&storage_);
  }

  [[nodiscard]] T& operator*() & noexcept { return value(); }
  [[nodiscard]] const T& operator*() const& noexcept { return value(); }
  [[nodiscard]] T&& operator*() && noexcept { return std::move(*this).value(); }

  template <class U>
  [[nodiscard]] T value_or(U&& fallback) const& {
    return has_value() ? value() : static_cast<T>(std::forward<U>(fallback));
  }

  template <class U>
  [[nodiscard]] T value_or(U&& fallback) && {
    return has_value() ? std::move(*this).value() : static_cast<T>(std::forward<U>(fallback));
  }

  template <class Fn>
  [[nodiscard]] auto map(Fn&& fn) const& -> Result<std::decay_t<decltype(std::forward<Fn>(fn)(value()))>> {
    using Out = std::decay_t<decltype(std::forward<Fn>(fn)(value()))>;
    if (!has_value()) {
      return error();
    }
    return Result<Out>(std::forward<Fn>(fn)(value()));
  }

  template <class Fn>
  [[nodiscard]] auto map(Fn&& fn) && -> Result<std::decay_t<decltype(std::forward<Fn>(fn)(std::move(*this).value()))>> {
    using Out = std::decay_t<decltype(std::forward<Fn>(fn)(std::move(*this).value()))>;
    if (!has_value()) {
      return error();
    }
    return Result<Out>(std::forward<Fn>(fn)(std::move(*this).value()));
  }
```
And mark `value()` / `error()` `noexcept` using `*std::get_if<0>(&storage_)` / `*std::get_if<1>(&storage_)`.

In `include/oascpp/binding/types.hpp` (`#include <cassert>`, `#include <type_traits>`), update `DecodeResult<T>` identically:
- `value()` (`&`, `const&`, `&&`) and `diagnostics()` (`const&`) assert active alternative and dereference `std::get_if` (`noexcept`).
- Add `[[nodiscard]] const ValidationResult& error() const& noexcept { return diagnostics(); }`.
- Add `operator->`, `operator*`, `value_or`, and `map` (returning `DecodeResult<Out>`).

- [ ] **Step 4: Run tests to verify they pass**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="*result*"`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/result.hpp include/oascpp/binding/types.hpp tests/test_result.cpp
git commit -m "feat(result): unify Result and DecodeResult ergonomics with pointer ops, value_or, and map"
```

---

### Task 3: Unified Binding Descriptors and `Bindings::verify<T>()`

**Files:**
- Modify: `include/oascpp/binding/types.hpp`
- Modify: `include/oascpp/binding/detail/traits.hpp`
- Modify: `include/oascpp/binding/bindings.hpp`
- Modify: `include/oascpp/binding/static_binding.hpp`
- Test: `tests/test_binding.cpp`, `tests/test_static_binding.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_binding.cpp` and `tests/test_static_binding.cpp`**

In `tests/test_binding.cpp`, add tests verifying `Bindings::verify<T>()` catches unregistered nested structs, unregistered enums inside `std::vector` / `std::optional`, unregistered discriminated variant alternatives, and handles recursive/valid registrations cleanly:

```cpp
struct UnregisteredInner {
  int x = 0;
};

enum class UnregisteredColor { red, blue };

struct OuterMissingNested {
  std::string title;
  std::vector<UnregisteredInner> items;
};

struct OuterMissingEnum {
  std::optional<UnregisteredColor> color;
};

TEST(OascppBinding, verify_detects_unregistered_nested_types_at_startup) {
  oascpp::Bindings bindings;
  EXPECT_FALSE(bindings.verify<OuterMissingNested>().has_value());
  EXPECT_EQ(bindings.verify<OuterMissingNested>().error().code, oascpp::ErrorCode::binding_not_registered);

  ASSERT_TRUE(bindings
                  .bind<OuterMissingNested>(oascpp::field("title", &OuterMissingNested::title),
                                            oascpp::field("items", &OuterMissingNested::items))
                  .has_value());
  // Outer is registered, but UnregisteredInner is not!
  const auto missing_inner = bindings.verify<OuterMissingNested>();
  EXPECT_FALSE(missing_inner.has_value());
  EXPECT_EQ(missing_inner.error().code, oascpp::ErrorCode::binding_not_registered);

  ASSERT_TRUE(bindings.bind<UnregisteredInner>(oascpp::field("x", &UnregisteredInner::x)).has_value());
  EXPECT_TRUE(bindings.verify<OuterMissingNested>().has_value());

  ASSERT_TRUE(bindings.bind<OuterMissingEnum>(oascpp::field("color", &OuterMissingEnum::color)).has_value());
  EXPECT_FALSE(bindings.verify<OuterMissingEnum>().has_value());
  ASSERT_TRUE(bindings.bind_enum<UnregisteredColor>({{"red", UnregisteredColor::red}}).has_value());
  EXPECT_TRUE(bindings.verify<OuterMissingEnum>().has_value());
}
```

In `tests/test_static_binding.cpp`, add a test proving `OASCPP_STATIC_BIND` and `OASCPP_STATIC_VARIANT` work directly with `oascpp::field(...)` and `oascpp::variant_case<Alt>(...)` (without requiring the `static_` prefix):

```cpp
struct UnifiedPoint {
  int x = 0;
  int y = 0;
};

struct UnifiedCircle {
  std::string kind;
  int r = 0;
};

struct UnifiedSquare {
  std::string kind;
  int side = 0;
};

using UnifiedShape = std::variant<UnifiedCircle, UnifiedSquare>;
```
(In global/top-level scope of `test_static_binding.cpp`):
```cpp
OASCPP_STATIC_BIND(UnifiedPoint, oascpp::field("x", &UnifiedPoint::x), oascpp::field("y", &UnifiedPoint::y));
OASCPP_STATIC_BIND(UnifiedCircle, oascpp::field("kind", &UnifiedCircle::kind), oascpp::field("r", &UnifiedCircle::r));
OASCPP_STATIC_BIND(UnifiedSquare, oascpp::field("kind", &UnifiedSquare::kind),
                   oascpp::field("side", &UnifiedSquare::side));
OASCPP_STATIC_VARIANT(UnifiedShape, "kind", oascpp::variant_case<UnifiedCircle>("circle"),
                      oascpp::variant_case<UnifiedSquare>("square"));
```
And test `oascpp::decode<UnifiedPoint>` + `oascpp::decode<UnifiedShape>`!

- [ ] **Step 2: Run test to verify compilation fails**

Run: `cmake --build build --target oascpp_tests`
Expected: FAIL (`Bindings::verify` missing; `oascpp::field` / `oascpp::variant_case` non-`constexpr` non-literal).

- [ ] **Step 3: Unify descriptors and implement `Bindings::verify<T>()`**

1. In `include/oascpp/binding/types.hpp`:
   - Make `FieldDescriptor<Owner, Member>` the single literal descriptor:
     ```cpp
     template <class Owner, class Member>
     struct FieldDescriptor {
       std::string_view name;
       Member Owner::* member;
     };

     template <class Owner, class Member>
     using BoundField = FieldDescriptor<Owner, Member>;

     template <class Owner, class Member>
     using StaticField = FieldDescriptor<Owner, Member>;

     template <class Owner, class Member>
     [[nodiscard]] constexpr FieldDescriptor<Owner, Member> field(std::string_view name,
                                                                  Member Owner::* member) noexcept {
       return {name, member};
     }

     template <class Owner, class Member>
     [[nodiscard]] constexpr FieldDescriptor<Owner, Member> static_field(std::string_view name,
                                                                         Member Owner::* member) noexcept {
       return {name, member};
     }
     ```
   - Make `VariantCase<Alt>` literal as well:
     ```cpp
     template <class Alt>
     struct VariantCase {
       using type = Alt;
       std::string_view tag;
     };

     template <class Alt>
     using StaticVariantCase = VariantCase<Alt>;

     template <class Alt>
     [[nodiscard]] constexpr VariantCase<Alt> variant_case(std::string_view tag) noexcept {
       return {tag};
     }

     template <class Alt>
     [[nodiscard]] constexpr VariantCase<Alt> static_variant_case(std::string_view tag) noexcept {
       return {tag};
     }
     ```
2. In `include/oascpp/binding/detail/traits.hpp`:
   - Since `StaticVariantCase<Alt>` is now an alias for `VariantCase<Alt>`, `is_static_variant_case<T>` aliases `is_variant_case<T>`.
3. In `include/oascpp/binding/bindings.hpp`:
   - Add private `OwnedField<Owner, Member>{ std::string name; Member Owner::* member; }` and `OwnedVariantCase<Alt>{ using type = Alt; std::string tag; }` so `Bindings::bind` and `Bindings::bind_variant` copy incoming `std::string_view` names/tags into `std::string` at registration time (`OwnedField<Owner, Member>{std::string(fields.name), fields.member}` inside a `std::tuple`), keeping runtime lifetime 100% safe even if a caller passed a temporary `std::string` to `field(...)`!
   - Add `[[nodiscard]]` to `bind`, `bind_enum`, `bind_custom`, `bind_variant`.
   - Add `std::unordered_map<std::type_index, std::function<Result<void>(const Bindings&, std::vector<std::type_index>&)>> verifiers_;` populated by `bind` and `bind_variant`, and implement `template <class T> [[nodiscard]] Result<void> verify() const` checking `verify_type<T>(visited)` recursively across `std::optional`, `std::vector`, `std::map`, `std::unordered_map`, `std::variant` (both `bind_variant` and generic `oneOf`), enums, and structs!

- [ ] **Step 4: Run tests to verify they pass (including `-fno-rtti` check on `static_binding.hpp`)**

Run:
```bash
cmake --build build && ./build/tests/oascpp_tests --gtest_filter="*Binding*:*StaticBinding*"
c++ -std=c++17 -fno-rtti -Wall -Wextra -Wpedantic -Iinclude -fsyntax-only -x c++ - <<'EOF'
#include <oascpp/binding/static_binding.hpp>
struct S { int id = 0; };
OASCPP_STATIC_BIND(S, oascpp::field("id", &S::id));
EOF
```
Expected: All tests PASS and `-fno-rtti` syntax check exits 0 with 0 warnings.

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/binding/types.hpp include/oascpp/binding/detail/traits.hpp include/oascpp/binding/bindings.hpp include/oascpp/binding/static_binding.hpp tests/test_binding.cpp tests/test_static_binding.cpp
git commit -m "feat(binding): unify field/variant_case descriptors and add Bindings::verify<T>()"
```

---

### Task 4: Validation Option Presets (`presets.hpp` & `formats.hpp`)

**Files:**
- Create: `include/oascpp/schema/presets.hpp`
- Modify: `include/oascpp/schema/formats.hpp`
- Test: `tests/test_formats_regex.cpp`

- [ ] **Step 1: Write failing test in `tests/test_formats_regex.cpp`**

Append to `tests/test_formats_regex.cpp` (including `<oascpp/schema/presets.hpp>`):

```cpp
TEST(OascppFormatsRegex, strict_validation_options_preset_enforces_patterns_and_formats) {
  using oascpp_test::Json;
  using oascpp_test::make_document;

  const auto schema = oascpp::schema::Schema::compile(make_document(Json::object({
      {"type", "object"},
      {"properties",
       Json::object({
           {"email", Json::object({{"type", "string"}, {"format", "email"}})},
           {"code", Json::object({{"type", "string"}, {"pattern", "^[A-Z]{3}$"}})},
       })},
      {"required", Json::array({"email", "code"})},
  })));
  ASSERT_TRUE(schema.has_value());

  const auto strict = oascpp::schema::make_strict_validation_options();
  EXPECT_TRUE(
      schema->validate(make_document(Json::object({{"email", "a@example.com"}, {"code", "ABC"}})).root(), strict).ok());
  EXPECT_FALSE(
      schema->validate(make_document(Json::object({{"email", "not-an-email"}, {"code", "ABC"}})).root(), strict).ok());
  EXPECT_FALSE(
      schema->validate(make_document(Json::object({{"email", "a@example.com"}, {"code", "ab1"}})).root(), strict).ok());

  const auto format_only = oascpp::schema::make_format_validation_options();
  EXPECT_FALSE(
      schema->validate(make_document(Json::object({{"email", "not-an-email"}, {"code", "ABC"}})).root(), format_only)
          .ok());
}
```

- [ ] **Step 2: Run test to verify compilation fails**

Run: `cmake --build build --target oascpp_tests`
Expected: FAIL (`oascpp/schema/presets.hpp` not found).

- [ ] **Step 3: Implement `make_format_validation_options()` and `make_strict_validation_options()`**

In `include/oascpp/schema/formats.hpp`, add:
```cpp
/** @brief Returns ValidationOptions with the built-in format checker and format_assertion enabled (no <regex>). */
[[nodiscard]] inline ValidationOptions make_format_validation_options(
    RegexValidator regex_validator = RegexValidator()) {
  ValidationOptions opts;
  opts.format_checker = make_default_format_checker(std::move(regex_validator));
  opts.format_assertion = true;
  return opts;
}
```

Create `include/oascpp/schema/presets.hpp`:
```cpp
/**
 * @file presets.hpp
 * @brief Opt-in ValidationOptions presets combining std::regex pattern matching and built-in format assertions.
 * @note Kept separate from validator.hpp so core headers and liboascpp.a remain <regex>-free.
 */

#pragma once

#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <oascpp/schema/validator.hpp>

namespace oascpp::schema {

/**
 * @brief Builds strict ValidationOptions with ECMAScript std::regex matching and all built-in format assertions.
 */
[[nodiscard]] inline ValidationOptions make_strict_validation_options() {
  ValidationOptions opts;
  opts.pattern_matcher = make_std_regex_matcher();
  opts.format_checker = make_default_format_checker(is_valid_std_regex);
  opts.format_assertion = true;
  return opts;
}

}  // namespace oascpp::schema
```

- [ ] **Step 4: Run tests to verify they pass (and verify `liboascpp.a` still links zero `<regex>` symbols)**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="*FormatsRegex*"`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/schema/formats.hpp include/oascpp/schema/presets.hpp tests/test_formats_regex.cpp
git commit -m "feat(schema): add opt-in strict and format validation option presets"
```

---

### Task 5: `openapi::Target` & `OperationView` Handle API + Document-Level Defaults

**Files:**
- Create: `include/oascpp/openapi/target.hpp`
- Modify: `include/oascpp/openapi/document.hpp`
- Modify: `include/oascpp/openapi/openapi.hpp`
- Modify: `src/openapi/document.cpp`
- Modify: `src/openapi/compiler.cpp`
- Modify: `tests/test_openapi_document.cpp`, `tests/test_openapi_3_2.cpp`, `tests/test_static_binding.cpp`, `benchmarks/bench_validate_decode.cpp`

- [ ] **Step 1: Design and write `include/oascpp/openapi/target.hpp` and updated `include/oascpp/openapi/document.hpp`**

1. In `openapi::CompileOptions` (`include/oascpp/openapi/document.hpp`), add:
   ```cpp
   schema::ValidationOptions validation_options;
   DecodeOptions decode_options;
   ```
2. On `openapi::Document`:
   - Pre-store three `schema::ValidationOptions` members initialized during `OpenApiCompiler::compile()`:
     `validation_none_`, `validation_request_`, `validation_response_` (where `validation_request_` and `validation_response_` inherit `options_.validation_options` and set `access_mode` to `request` / `response` when `options_.validation_options.access_mode == AccessMode::none`), plus `DecodeOptions default_decode_options_`.
   - Expose:
     ```cpp
     [[nodiscard]] const schema::ValidationOptions& default_validation_options(
         schema::AccessMode default_access = schema::AccessMode::none) const noexcept;
     [[nodiscard]] const DecodeOptions& default_decode_options() const noexcept;

     [[nodiscard]] Result<Target> schema_target(std::string_view schema_name) const;
     [[nodiscard]] Result<OperationView> operation(std::string_view operation_id) const;
     [[nodiscard]] Result<OperationView> operation(std::string_view method, std::string_view path_template) const;
     ```
   - Remove the 10 `validate_*` and 20 `decode_*` combinatorial overloads from `Document`.
3. In `include/oascpp/openapi/target.hpp`:
   - `class Target`:
     - Holds `const Document* doc_ = nullptr;`, `schema::SchemaId schema_id_ = schema::no_schema;`, `schema::AccessMode default_access_ = schema::AccessMode::none;`.
     - Accessors: `valid() const noexcept`, `schema_id() const noexcept`, `default_access_mode() const noexcept`.
     - Validation:
       - `[[nodiscard]] ValidationResult validate(ValueView instance) const;` — borrows `doc_->default_validation_options(default_access_)` by const reference (**0 copies of `std::function`, 0 heap allocations!**).
       - `[[nodiscard]] ValidationResult validate(ValueView instance, schema::ValidationOptions options) const;` — applies `default_access_` if `options.access_mode == AccessMode::none`.
     - Static Decode (`BindingTraits<T>`):
       - `template <class T> [[nodiscard]] DecodeResult<T> decode(ValueView instance) const` — validates with `validate(instance)`, then calls `oascpp::decode<T>(instance, doc_->schemas(), schema_id_, doc_->default_decode_options())`.
       - `template <class T> [[nodiscard]] DecodeResult<T> decode(ValueView instance, schema::ValidationOptions validation_options, DecodeOptions decode_options = {}) const`
     - Runtime Decode (`Bindings`):
       - `template <class T> [[nodiscard]] DecodeResult<T> decode(ValueView instance, const Bindings& bindings) const`
       - `template <class T> [[nodiscard]] DecodeResult<T> decode(ValueView instance, const Bindings& bindings, schema::ValidationOptions validation_options, DecodeOptions decode_options = {}) const`
   - `class OperationView`:
     - Holds `const Document* doc_ = nullptr;`, `const Operation* op_ = nullptr;`.
     - `[[nodiscard]] const Operation& model() const noexcept { return *op_; }`
     - `[[nodiscard]] const Operation* operator->() const noexcept { return op_; }`
     - `[[nodiscard]] Result<Target> request_body(std::string_view media_type = "application/json") const;`
     - `[[nodiscard]] Result<Target> response(int status_code, std::string_view media_type = "application/json") const;`
     - `[[nodiscard]] Result<Target> request_item(std::string_view media_type) const;`
     - `[[nodiscard]] Result<Target> response_item(int status_code, std::string_view media_type) const;`

- [ ] **Step 2: Implement `Target`, `OperationView`, and `Document` methods in `src/openapi/document.cpp` and `src/openapi/compiler.cpp`**

- Move target resolution helpers cleanly into `OperationView::request_body`, `OperationView::response`, `OperationView::request_item`, `OperationView::response_item`, and `Document::schema_target` / `Document::operation`.
- When an operation is not found, `Document::operation(...)` returns `Error{ErrorCode::route_not_found, "Operation not found"}`.
- In `OpenApiCompiler::compile()` (`src/openapi/compiler.cpp`), populate `doc_.validation_none_`, `doc_.validation_request_`, `doc_.validation_response_`, and `doc_.default_decode_options_` from `options_`.

- [ ] **Step 3: Update tests and benchmarks to use `Target` / `OperationView` and add tests for Document-level default options**

- Migrate `tests/test_openapi_document.cpp`, `tests/test_openapi_3_2.cpp`, `tests/test_static_binding.cpp`, and `benchmarks/bench_validate_decode.cpp` to `api.schema_target(...)` and `api.operation(...)->request_body(...)` / `response(...)` / `request_item(...)` / `response_item(...)`.
- Add dedicated test `DocumentDefaultValidationOptionsAreInheritedByTargets` in `tests/test_openapi_document.cpp` verifying that setting `compile_opts.validation_options = js::make_strict_validation_options()` enforces `pattern` and `format` automatically on `target->validate(instance)` and `target->decode<T>(instance)` without passing options at each call site, and that per-call `ValidationOptions` override them cleanly.
- In `benchmarks/bench_validate_decode.cpp`, benchmark resolved `Target` reuse (`target.decode<BenchUser>(root)` and `target.decode<BenchUser>(root, f.bindings)`) and verify `allocs/op=0 bytes/op=0`.

- [ ] **Step 4: Build and run full test suite + Release benchmarks**

Run:
```bash
cmake --build build && ctest --test-dir build -E oascpp_example_user_registration --output-on-failure
```
(Note: `examples/user_registration/main.cpp` is rewritten in Task 7; temporarily update its single `decode_request_body` call or update it here so all 4 CTest targets stay green at every commit!)
Ensure **all 4 CTest targets** (`oascpp_tests`, `oascpp_conformance_tests`, `oascpp_example_petstore`, `oascpp_example_user_registration`) compile and pass before committing!

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/openapi/target.hpp include/oascpp/openapi/document.hpp include/oascpp/openapi/openapi.hpp src/openapi/document.cpp src/openapi/compiler.cpp tests/test_openapi_document.cpp tests/test_openapi_3_2.cpp tests/test_static_binding.cpp benchmarks/bench_validate_decode.cpp examples/user_registration/main.cpp
git commit -m "feat(openapi): replace combinatorial overloads with Target/OperationView handles and document defaults"
```

---

### Task 6: One-Step Adapter Loaders (`load_schema` and `load_openapi`)

**Files:**
- Modify: `include/oascpp/adapters/nlohmann_json.hpp`
- Modify: `include/oascpp/adapters/yaml_cpp.hpp`
- Test: `tests/test_nlohmann_json.cpp`, `tests/test_yaml_cpp.cpp`

- [ ] **Step 1: Write failing tests in `tests/test_nlohmann_json.cpp` and `tests/test_yaml_cpp.cpp`**

In `tests/test_nlohmann_json.cpp` (inside `#if OASCPP_HAS_NLOHMANN_JSON`):
```cpp
TEST(OascppNlohmannJson, load_schema_and_load_openapi_one_step) {
  auto schema = oascpp::adapters::nlohmann_json::load_schema(R"({"type":"integer","minimum":10})");
  ASSERT_TRUE(schema.has_value());
  auto ok_val = oascpp::adapters::nlohmann_json::try_parse("12");
  ASSERT_TRUE(ok_val.has_value());
  EXPECT_TRUE(schema->validate(ok_val->root()).ok());

  EXPECT_EQ(oascpp::adapters::nlohmann_json::load_schema("{bad json").error().code, oascpp::ErrorCode::parse_error);

  auto api = oascpp::adapters::nlohmann_json::load_openapi(R"({
    "openapi": "3.1.0",
    "info": {"title": "T", "version": "1.0"},
    "paths": {}
  })");
  ASSERT_TRUE(api.has_value());
  EXPECT_EQ(api->info().title, "T");
}
```
Add matching YAML tests in `tests/test_yaml_cpp.cpp` (inside `#if OASCPP_HAS_YAML_CPP`) testing `oascpp::adapters::yaml_cpp::load_schema` and `oascpp::adapters::yaml_cpp::load_openapi`.

- [ ] **Step 2: Run test to verify compilation fails**

Run: `cmake --build build --target oascpp_tests`
Expected: FAIL (`load_schema` / `load_openapi` not declared).

- [ ] **Step 3: Implement `load_schema` and `load_openapi` in both adapters**

In `include/oascpp/adapters/nlohmann_json.hpp` (inside `#if OASCPP_HAS_NLOHMANN_JSON`, adding `#include "oascpp/openapi/document.hpp"` and `#include "oascpp/schema/schema.hpp"`):
```cpp
/** @brief Parses JSON text and compiles it into an owning schema::Schema in one step. */
[[nodiscard]] inline Result<schema::Schema> load_schema(
    std::string_view input, const schema::CompileOptions& options = schema::CompileOptions()) {
  Result<ParsedDocument> parsed = try_parse(input);
  if (!parsed) {
    return parsed.error();
  }
  return schema::Schema::compile(std::move(parsed).value(), options);
}

/** @brief Parses JSON text and compiles it into an owning openapi::Document in one step. */
[[nodiscard]] inline Result<openapi::Document> load_openapi(
    std::string_view input, openapi::CompileOptions options = openapi::CompileOptions()) {
  Result<ParsedDocument> parsed = try_parse(input);
  if (!parsed) {
    return parsed.error();
  }
  return openapi::Document::compile(std::move(parsed).value(), std::move(options));
}
```

In `include/oascpp/adapters/yaml_cpp.hpp` (inside `#if OASCPP_HAS_YAML_CPP`, adding `#include "oascpp/openapi/document.hpp"` and `#include "oascpp/schema/schema.hpp"`):
```cpp
/** @brief Parses YAML text and compiles it into an owning schema::Schema in one step. */
[[nodiscard]] inline Result<schema::Schema> load_schema(
    std::string_view input, const schema::CompileOptions& options = schema::CompileOptions(),
    std::size_t max_parse_depth = 128) {
  Result<ParsedDocument> parsed = try_parse(input, max_parse_depth);
  if (!parsed) {
    return parsed.error();
  }
  return schema::Schema::compile(std::move(parsed).value(), options);
}

/** @brief Parses YAML text and compiles it into an owning openapi::Document in one step. */
[[nodiscard]] inline Result<openapi::Document> load_openapi(
    std::string_view input, openapi::CompileOptions options = openapi::CompileOptions(),
    std::size_t max_parse_depth = 128) {
  Result<ParsedDocument> parsed = try_parse(input, max_parse_depth);
  if (!parsed) {
    return parsed.error();
  }
  return openapi::Document::compile(std::move(parsed).value(), std::move(options));
}
```

- [ ] **Step 4: Run tests to verify they pass**

Run: `cmake --build build && ./build/tests/oascpp_tests --gtest_filter="*NlohmannJson*:*YamlCpp*"`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add include/oascpp/adapters/nlohmann_json.hpp include/oascpp/adapters/yaml_cpp.hpp tests/test_nlohmann_json.cpp tests/test_yaml_cpp.cpp
git commit -m "feat(adapters): add one-step load_schema and load_openapi helpers"
```

---

### Task 7: Polish `examples/user_registration` and `README.md`, Run Final Verification & Benchmarks

**Files:**
- Modify: `examples/user_registration/main.cpp`
- Modify: `README.md`

- [ ] **Step 1: Simplify `examples/user_registration/main.cpp` onto the full Phase 1 API**

Use:
- `oa::CompileOptions compile_options; compile_options.base_uri = std::string(kBaseUri); compile_options.validation_options = js::make_strict_validation_options();`
- `auto api = jadapter::load_openapi(document_text, std::move(compile_options));`
- `if (auto check = bindings.verify<RegistrationRequest>(); !check) return report(check.error().message);`
- Resolve once before the input loop:
  `auto op = api->operation(kOperationId);`
  `auto register_body = op->request_body(kMediaType);`
- Inside the loop:
  `auto decoded = register_body->decode<RegistrationRequest>(instance.root(), bindings);`
  and use `decoded.error().status()` + `decoded.error().summary(1)` instead of 30 lines of manual error formatting!

- [ ] **Step 2: Update `README.md` Quick-Start & Feature Map**

Update `README.md` sections `### OpenAPI`, `### Bindings`, `### Adapters`, and `### Validate and decode an OpenAPI request` to showcase `load_openapi`, `make_strict_validation_options()`, `doc->operation("registerUser")->request_body("application/json")`, `target->decode<RegistrationRequest>(...)`, `ValidationStatus`, and `summary()`.

- [ ] **Step 3: Full verification (CTest, ASan+UBSan, `-fno-rtti`, and Release Google Benchmark)**

Run:
```bash
cmake --build build && ctest --test-dir build --output-on-failure
```
Run ASan+UBSan build (`build-asan` offline using `build/_deps/*-src`, then `rm -rf build-asan`) and Release benchmark build (`build-bench` offline using `build/_deps/benchmark-src`, then `rm -rf build-bench`), confirming:
- 4/4 CTest targets pass (including all 2310 conformance tests).
- 0 compiler warnings under `-Wall -Wextra -Wpedantic`.
- 0 sanitizer issues under ASan+UBSan.
- `0 allocs/op, 0 bytes/op` across all 6 Release benchmarks.

- [ ] **Step 4: Commit**

```bash
git add examples/user_registration/main.cpp README.md
git commit -m "docs(examples): update user_registration and README to Phase 1 ergonomic API"
```
