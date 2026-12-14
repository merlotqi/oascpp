/**
 * @file result.hpp
 * @brief Result<T>: a value or a single error for cold, fallible entry points.
 */

#pragma once

// Accumulating ValidationResult would be noise for parsing, loading and compilation.

#include <cassert>
#include <oascpp/error.hpp>
#include <optional>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace oascpp {

/** @brief Single error payload with a std::error_code and informational message. */
struct Error {
  std::error_code code;
  std::string message;
};

/**
 * @brief Either a value of type T or one Error.
 * @tparam T Value type; must be movable.
 * @note Intended for cold calls; validation hot paths use ValidationResult instead.
 */
template <class T>
class Result {
 public:
  Result(T value) : storage_(std::move(value)) {}
  Result(Error error) : storage_(std::move(error)) {}

  [[nodiscard]] bool has_value() const noexcept { return storage_.index() == 0; }
  explicit operator bool() const noexcept { return has_value(); }

  [[nodiscard]] T& value() & noexcept {
    assert(has_value());
    return *std::get_if<0>(&storage_);
  }

  [[nodiscard]] const T& value() const& noexcept {
    assert(has_value());
    return *std::get_if<0>(&storage_);
  }

  [[nodiscard]] T&& value() && noexcept {
    assert(has_value());
    return std::move(*std::get_if<0>(&storage_));
  }

  [[nodiscard]] const Error& error() const& noexcept {
    assert(!has_value());
    return *std::get_if<1>(&storage_);
  }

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
      return Result<Out>(error());
    }
    return Result<Out>(std::forward<Fn>(fn)(value()));
  }

  template <class Fn>
  [[nodiscard]] auto map(Fn&& fn) && -> Result<std::decay_t<decltype(std::forward<Fn>(fn)(std::move(*this).value()))>> {
    using Out = std::decay_t<decltype(std::forward<Fn>(fn)(std::move(*this).value()))>;
    if (!has_value()) {
      return Result<Out>(std::move(*std::get_if<1>(&storage_)));
    }
    return Result<Out>(std::forward<Fn>(fn)(std::move(*this).value()));
  }

 private:
  std::variant<T, Error> storage_;
};

/** @brief Specialisation of Result for operations that return no value. */
template <>
class Result<void> {
 public:
  Result() noexcept = default;
  Result(Error error) : error_(std::move(error)) {}

  [[nodiscard]] bool has_value() const noexcept { return !error_.has_value(); }
  explicit operator bool() const noexcept { return has_value(); }

  [[nodiscard]] const Error& error() const& noexcept {
    assert(!has_value());
    return *error_;
  }

 private:
  std::optional<Error> error_;
};

}  // namespace oascpp
