#pragma once

// RFC 6901 JSON Pointer and Relative JSON Pointer validators.

#include <cstddef>
#include <oascpp/schema/detail/format_chars.hpp>
#include <string_view>

namespace oascpp::schema::detail {

[[nodiscard]] inline bool is_valid_json_pointer(std::string_view value) {
  if (value.empty()) {
    return true;
  }
  if (value.front() != '/') {
    return false;
  }
  for (std::size_t index = 1; index < value.size(); ++index) {
    if (value[index] == '~') {
      if (index + 1 >= value.size() || (value[index + 1] != '0' && value[index + 1] != '1')) {
        return false;
      }
      ++index;
    }
  }
  return true;
}

[[nodiscard]] inline bool is_valid_relative_json_pointer(std::string_view value) {
  if (value.empty()) {
    return false;
  }
  std::size_t position = 0;
  if (value.front() == '0') {
    position = 1;
  } else if (value.front() >= '1' && value.front() <= '9') {
    position = 1;
    while (position < value.size() && is_digit(value[position])) {
      ++position;
    }
  } else {
    return false;
  }
  if (position == value.size()) {
    return true;
  }
  if (value[position] == '#') {
    return position + 1 == value.size();
  }
  if (value[position] != '/') {
    return false;
  }
  return is_valid_json_pointer(value.substr(position));
}

}  // namespace oascpp::schema::detail
