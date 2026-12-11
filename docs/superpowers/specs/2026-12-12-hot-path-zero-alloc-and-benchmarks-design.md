# Validation Hot-Path Zero-Allocation, Sorted Property Lookup & Micro-Benchmarks — Design Spec

**Date:** 2026-12-12  
**Status:** Approved  
**Target Version:** `oascpp` 0.9.0  
**Builds on:** `oascpp` `0.8.0`

---

## 1. Purpose and Goals

Eliminate remaining heap allocations and linear-scan overhead on the validation and decoding hot paths, and add a zero-dependency micro-benchmark suite that measures both latency and exact heap allocation counts:

1. **Stack-buffered `SmallVector<T, N>` (`include/oascpp/detail/small_vector.hpp`)**:
   - Inline stack storage for up to `N` elements with automatic fallback to `std::vector<T>` when depth exceeds `N`.
   - Used in `ValidationRun` (`active_`, `schema_stack_`, `dynamic_scope_`, `instance_tokens_`) and `DecodeContext` (`tokens`), achieving **0 heap allocations** on error-free validation and path tracking for typical documents (depth <= 32).
2. **Non-owning `const ValidationOptions&` in `ValidationRun` & free `validate`/`evaluate`**:
   - Store `const ValidationOptions& options_` in `ValidationRun` instead of copying `ValidationOptions` (and its two `std::function`s) on every `Validator::validate()` / `evaluate()` call.
   - Have free functions `schema::validate(...)` and `schema::evaluate(...)` take `const ValidationOptions&` and construct `ValidationRun` directly, avoiding any copy of `ValidationOptions`.
3. **Compile-time sorted `properties` + binary search**:
   - Sort `SchemaNode::properties` entries lexicographically by key in `SchemaCompiler::compile_member_map` (only for `"properties"`, zero extra memory).
   - In `ValidationRun::find_property`: linear scan for `run.count <= 8`, binary search (`O(log N)`) for `run.count > 8`.
4. **Zero-dependency micro-benchmark suite (`benchmarks/bench_validate_decode.cpp`)**:
   - Opt-in via `option(OASCPP_BUILD_BENCHMARKS "Build oascpp micro-benchmarks" OFF)` in `CMakeLists.txt`.
   - Measures latency (ns/op) and exact heap allocations/op (via custom `operator new` counter) for:
     - Small-object `Validator::validate` (`flag` mode -> 0 allocs/op)
     - 32-property object `Validator::validate` (`flag` mode -> 0 allocs/op + binary search)
     - Dynamic `Bindings::decode<T>` vs Static `oascpp::decode<T>`
     - End-to-end `openapi::Document::decode_request_body<T>` (dynamic vs static)
   - Also add a dedicated unit test in `tests/test_schema.cpp` (or `tests/test_schema_session.cpp`) verifying large-object `properties` (>8 keys) binary search correctness.
