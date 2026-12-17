/**
 * @file target.hpp
 * @brief Lightweight Target and OperationView handles for validating and decoding
 *        against a compiled OpenAPI Document.
 *
 * Resolve an OperationView or Target once (at startup or route registration),
 * then call validate() or decode<T>() per request/response with zero repeated
 * lookups and zero ValidationOptions copies on the default hot path.
 *
 * RTTI boundary: the compile-time decode<T>() overloads are always available and
 * need no RTTI. The runtime `Bindings` overloads are declared only when the
 * translation unit is compiled with RTTI enabled (`__cpp_rtti` / `_CPPRTTI`),
 * because the registry keys decoders by `std::type_index`. A `-fno-rtti` build
 * therefore sees a complete, self-contained header instead of failing deep inside
 * the binding registry. `OASCPP_OPENAPI_HAS_RUNTIME_BINDINGS` reports which
 * configuration the current translation unit got, for code that has to compile
 * both ways.
 */

#pragma once

#include <oascpp/binding/types.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/document.hpp>
#include <oascpp/openapi/model.hpp>
#include <oascpp/result.hpp>
#include <oascpp/schema/compiled_schema.hpp>
#include <oascpp/schema/validator.hpp>
#include <oascpp/value.hpp>
#include <optional>
#include <string_view>
#include <utility>

// static_binding.hpp is RTTI-free; binding.hpp adds the type_index-based
// registry, which cannot be compiled without RTTI.
#if defined(__cpp_rtti) || defined(_CPPRTTI)
#include <oascpp/binding.hpp>
#define OASCPP_OPENAPI_HAS_RUNTIME_BINDINGS 1
#else
#include <oascpp/binding/static_binding.hpp>
#define OASCPP_OPENAPI_HAS_RUNTIME_BINDINGS 0
#endif

namespace oascpp::openapi {

/**
 * @brief Lightweight 3-word value handle to a resolved schema target in a Document.
 * @note Borrows a pointer to the owning Document; valid only while that Document
 *       remains alive. Safe to copy and share across threads.
 */
class Target {
 public:
  Target() = default;

  [[nodiscard]] bool valid() const noexcept { return doc_ != nullptr && schema_id_ != schema::no_schema; }
  [[nodiscard]] schema::SchemaId schema_id() const noexcept { return schema_id_; }
  [[nodiscard]] schema::AccessMode default_access_mode() const noexcept { return default_access_; }

  /** @brief Validates @p instance using the Document's preconfigured default ValidationOptions. */
  [[nodiscard]] ValidationResult validate(ValueView instance) const;

  /**
   * @brief Validates @p instance with explicit per-call ValidationOptions.
   * @note When @p options.access_mode is AccessMode::none, this target's
   *       default_access_mode() is applied.
   */
  [[nodiscard]] ValidationResult validate(ValueView instance, const schema::ValidationOptions& options) const;

  // Static binding decode<T> (uses BindingTraits<T> / oascpp::decode<T>, -fno-rtti safe).
  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView instance) const {
    ValidationResult vr = validate(instance);
    if (!vr.ok()) {
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    return oascpp::decode<T>(instance, doc_->schemas(), schema_id_, doc_->default_decode_options());
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView instance, const schema::ValidationOptions& validation_options,
                                       std::optional<DecodeOptions> decode_options = std::nullopt) const {
    ValidationResult vr = validate(instance, validation_options);
    if (!vr.ok()) {
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    return oascpp::decode<T>(instance, doc_->schemas(), schema_id_,
                             decode_options ? *decode_options : doc_->default_decode_options());
  }

#if OASCPP_OPENAPI_HAS_RUNTIME_BINDINGS
  // Runtime binding decode<T> (uses Bindings::decode<T>). Absent in -fno-rtti builds.
  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView instance, const Bindings& bindings) const {
    ValidationResult vr = validate(instance);
    if (!vr.ok()) {
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    return bindings.decode<T>(instance, doc_->schemas(), schema_id_, doc_->default_decode_options());
  }

  template <class T>
  [[nodiscard]] DecodeResult<T> decode(ValueView instance, const Bindings& bindings,
                                       const schema::ValidationOptions& validation_options,
                                       std::optional<DecodeOptions> decode_options = std::nullopt) const {
    ValidationResult vr = validate(instance, validation_options);
    if (!vr.ok()) {
      return DecodeResult<T>::from_diagnostics(std::move(vr));
    }
    return bindings.decode<T>(instance, doc_->schemas(), schema_id_,
                              decode_options ? *decode_options : doc_->default_decode_options());
  }
#endif  // OASCPP_OPENAPI_HAS_RUNTIME_BINDINGS

 private:
  friend class Document;
  friend class OperationView;

  Target(const Document* doc, schema::SchemaId schema_id, schema::AccessMode default_access) noexcept
      : doc_(doc), schema_id_(schema_id), default_access_(default_access) {}

  const Document* doc_ = nullptr;
  schema::SchemaId schema_id_ = schema::no_schema;
  schema::AccessMode default_access_ = schema::AccessMode::none;
};

/**
 * @brief Lightweight 2-pointer handle to a resolved Operation in a Document.
 * @note Borrows pointers into the owning Document; valid only while that Document
 *       remains alive.
 */
class OperationView {
 public:
  OperationView() = default;

  [[nodiscard]] bool valid() const noexcept { return doc_ != nullptr && op_ != nullptr; }
  [[nodiscard]] const Operation& model() const noexcept { return *op_; }
  [[nodiscard]] const Operation* operator->() const noexcept { return op_; }

  /** @brief Resolves the request body schema for @p media_type (access mode defaults to request). */
  [[nodiscard]] Result<Target> request_body(std::string_view media_type = "application/json") const;

  /**
   * @brief Resolves the response body schema for @p status_code and @p media_type
   *        (access mode defaults to response).
   * @note Status precedence: exact code, then "Nxx" range, then "default".
   */
  [[nodiscard]] Result<Target> response(int status_code, std::string_view media_type = "application/json") const;

  /** @brief Resolves the OpenAPI 3.2 streaming request itemSchema for @p media_type. */
  [[nodiscard]] Result<Target> request_item(std::string_view media_type) const;

  /** @brief Resolves the OpenAPI 3.2 streaming response itemSchema for @p status_code and @p media_type. */
  [[nodiscard]] Result<Target> response_item(int status_code, std::string_view media_type) const;

 private:
  friend class Document;

  OperationView(const Document* doc, const Operation* op) noexcept : doc_(doc), op_(op) {}

  const Document* doc_ = nullptr;
  const Operation* op_ = nullptr;
};

}  // namespace oascpp::openapi
