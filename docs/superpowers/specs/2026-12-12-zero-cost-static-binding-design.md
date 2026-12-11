# Zero-Cost Compile-Time Static Bindings & Zero-Allocation Decode Path — Design Spec

**Date:** 2026-12-12  
**Status:** Approved  
**Target Version:** `oascpp` 0.8.0  
**Builds on:** `oascpp` `0.7.0`

---

## 1. Purpose and Goals

Eliminate runtime abstraction overhead in the JSON-to-C++ decoding layer:

1. **Zero-allocation decode path tracking (benefits both dynamic `Bindings` and static decoding)**:
   - Replace eager `ErrorPath` (`std::string` allocations per field on the happy path) inside `detail::DecodeContext` with a lightweight `std::vector<LocationToken>` storing `std::string_view` / `std::size_t`, materializing `ErrorPath` only when `report()` is actually called.
2. **Zero-cost compile-time static binding (`include/oascpp/binding/static_binding.hpp`)**:
   - Provide `oascpp::BindingTraits<T>` + `constexpr` descriptors (`StaticField`, `EnumEntry`, `StaticVariantCase`, `VariantDefault`) and convenience macros (`OASCPP_STATIC_BIND`, `OASCPP_STATIC_ENUM`, `OASCPP_STATIC_VARIANT`).
   - **0 hash-map lookups**, **0 `std::function` indirect calls**, **0 RTTI (`-fno-rtti` compatible)**, **0 startup registration**, full compiler inlining across nested structs, and compile-time `static_assert` errors for unbound types.
   - Full feature parity with dynamic `Bindings`: primitives, `std::optional`, `std::vector`, `std::map`/`std::unordered_map`, structs, enums, custom decoders, discriminated `std::variant` (with `variant_default<Alt>()`), generic `std::variant` `oneOf`, and Schema `default` fallback.
3. **One-step static decode overloads on `openapi::Document`**:
   - Add `Bindings`-free overloads for `decode_schema<T>`, `decode_request_body<T>`, `decode_response_body<T>`, `decode_request_item<T>`, and `decode_response_item<T>` that invoke `oascpp::decode<T>(...)` directly.
4. **Coexistence with dynamic `Bindings`**:
   - Existing runtime `oascpp::Bindings` remains available and unchanged for dynamic registration use cases, and automatically benefits from the zero-allocation `DecodeContext` path tracking.

---

## 2. Public API Design

### 2.1 `constexpr` Descriptors (`include/oascpp/binding/types.hpp`)

```cpp
template <class Owner, class Member>
struct StaticField {
  std::string_view name;
  Member Owner::* member;
};

template <class Owner, class Member>
[[nodiscard]] constexpr StaticField<Owner, Member> static_field(std::string_view name,
                                                                Member Owner::* member) noexcept {
  return {name, member};
}

template <class E>
struct EnumEntry {
  std::string_view name;
  E value;
};

template <class E>
[[nodiscard]] constexpr EnumEntry<E> enum_entry(std::string_view name, E value) noexcept {
  return {name, value};
}

template <class Alt>
struct StaticVariantCase {
  using type = Alt;
  std::string_view tag;
};

template <class Alt>
[[nodiscard]] constexpr StaticVariantCase<Alt> static_variant_case(std::string_view tag) noexcept {
  return {tag};
}
```

### 2.2 `BindingTraits<T>` & Macros (`include/oascpp/binding/static_binding.hpp`)

```cpp
template <class T, class Enable = void>
struct BindingTraits {};
```

Four specialization shapes (detected at compile time via SFINAE traits in `detail`):
1. **Custom decoder**: `static Result<T> decode(ValueView input)` (checked first after `std::optional` unwrapping).
2. **Struct**: `static constexpr auto fields() noexcept` returning `std::tuple<StaticField<T, M>...>`.
3. **Enum**: `static constexpr auto entries() noexcept` returning `std::array<EnumEntry<E>, N>` (or any `constexpr` range of `EnumEntry<E>`).
4. **Discriminated `std::variant`**: `static constexpr std::string_view discriminator = "...";` + `static constexpr auto cases() noexcept` returning `std::tuple<...>` of `StaticVariantCase<Alt>` and at most one `VariantDefault<DefaultAlt>`.

Convenience macros:
- `OASCPP_STATIC_BIND(Type, ...)`
- `OASCPP_STATIC_ENUM(EnumType, ...)`
- `OASCPP_STATIC_VARIANT(VariantType, discriminator_name, ...)`

Free entry points in `namespace oascpp`:
```cpp
template <class T>
[[nodiscard]] DecodeResult<T> decode(ValueView input);

template <class T>
[[nodiscard]] DecodeResult<T> decode(ValueView input, const schema::CompiledSchema& schema,
                                     schema::SchemaId entry, DecodeOptions options = {});
```

### 2.3 Zero-Allocation `DecodeContext` (`include/oascpp/binding/detail/decode_helpers.hpp`)

```cpp
struct DecodeLocationToken {
  std::string_view key;
  std::size_t index = 0;
  bool is_index = false;
};

struct DecodeContext {
  std::vector<DecodeLocationToken> tokens;
  ValidationResult errors;
  const schema::CompiledSchema* schema = nullptr;
  schema::SchemaId current_schema = schema::no_schema;
  DecodeOptions options;

  void push_key(std::string_view key);
  void push_index(std::size_t index);
  void pop_back() noexcept;
  [[nodiscard]] ErrorPath materialize_path() const;
  bool report(ErrorCode code, std::string_view message, ValueView input, std::string_view expected = {});
};
```

### 2.4 `openapi::Document` Static Overloads (`include/oascpp/openapi/document.hpp`)

Add `Bindings`-free overloads for all 9 `decode_*<T>` methods (`decode_schema`, `decode_request_body` x2, `decode_response_body` x2, `decode_request_item` x2, `decode_response_item` x2) delegating to a private `static_decode_with_target<T>` helper that validates then calls `oascpp::decode<T>(instance, compiled_schemas_, target.value(), decode_options)`.

---

## 3. Verification Criteria

1. `tests/test_static_binding.cpp`: tests structs, nested structs, vectors, maps, enums, custom decoders, discriminated variants (with and without `variant_default`), generic `oneOf` variants, Schema `default` fallback, and `openapi::Document` static decode (body & streaming item).
2. **`-fno-rtti` verification**: compile a dedicated test TU (or standalone syntax/compile check) including `<oascpp/binding/static_binding.hpp>` with `-fno-rtti -Wall -Wextra -Wpedantic -Werror` and confirm zero errors and zero warnings.
3. All `oascpp_tests`, `oascpp_example_*`, and ASan + UBSan builds pass with 0 warnings.
