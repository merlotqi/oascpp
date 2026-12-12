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
#include <utility>
#include <variant>

namespace oascpp {

/** @brief Single error payload with a stable code and informational message. */
struct Error {
  ErrorCode code = ErrorCode::none;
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

  [[nodiscard]] T& value() & {
    assert(has_value());
    return std::get<T>(storage_);
  }

  [[nodiscard]] const T& value() const& {
    assert(has_value());
    return std::get<T>(storage_);
  }

  [[nodiscard]] T&& value() && {
    assert(has_value());
    return std::get<T>(std::move(storage_));
  }

  [[nodiscard]] const Error& error() const& {
    assert(!has_value());
    return std::get<Error>(storage_);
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

  [[nodiscard]] const Error& error() const& {
    assert(!has_value());
    return *error_;
  }

 private:
  std::optional<Error> error_;
};

}  // namespace oascpp
