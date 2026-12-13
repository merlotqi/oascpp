/**
 * @file compiler_storage.cpp
 * @brief Pool writers for compiled runs, plus the scalar readers they need.
 *
 * Every run in the graph (SchemaRun and DependentEntry::run) is an (off, count)
 * slice into a shared pool. A writer appends the whole batch first and only then
 * records the offset, so an already-written run never moves while nested compiles
 * append further runs after it.
 *
 * Exactly two runs are sorted, because exactly two lookups are binary-searched at
 * validation time: `properties` by key and `required` by name. Everything else
 * keeps source order, which is observable through error order and annotation
 * order, so it must not be reordered for convenience.
 */

#include <algorithm>
#include <cmath>

#include "compiler_impl.hpp"

namespace oascpp::schema {

[[nodiscard]] SchemaRun SchemaCompiler::compile_schema_run(ValueView array, const char* keyword) {
  SchemaRun run;
  if (failed_) {
    return run;
  }
  if (!array.is_array()) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be an array of schemas");
    return run;
  }
  std::vector<SchemaId> children;
  children.reserve(array.size());
  for (const ValueView element : array) {
    const SchemaId id = compile_schema(element);
    if (failed_) {
      return run;
    }
    children.push_back(id);
  }
  // Pools are appended in one contiguous batch: a SchemaRun stays valid while
  // nested compiles append further runs after it.
  run.off = static_cast<std::uint32_t>(schema_.subschemas_.size());
  run.count = static_cast<std::uint32_t>(children.size());
  schema_.subschemas_.insert(schema_.subschemas_.end(), children.begin(), children.end());
  return run;
}

[[nodiscard]] SchemaRun SchemaCompiler::compile_name_run(ValueView array, const char* keyword) {
  SchemaRun run;
  if (failed_) {
    return run;
  }
  if (!array.is_array()) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be an array of strings");
    return run;
  }
  std::vector<NameEntry> entries;
  entries.reserve(array.size());
  for (const ValueView element : array) {
    if (!element.is_string()) {
      fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " entries must be strings");
      return run;
    }
    NameEntry entry;
    append_text(entry.off, entry.len, element.as_string());
    entries.push_back(entry);
  }
  // Duplicates in `required` are harmless but would be reported twice, so
  // collapse them; other name runs keep their original order.
  if (std::string_view(keyword) == "required" && entries.size() > 1) {
    std::stable_sort(entries.begin(), entries.end(), [this](const NameEntry& lhs, const NameEntry& rhs) {
      return schema_.name(lhs) < schema_.name(rhs);
    });
    entries.erase(std::unique(entries.begin(), entries.end(),
                              [this](const NameEntry& lhs, const NameEntry& rhs) {
                                return schema_.name(lhs) == schema_.name(rhs);
                              }),
                  entries.end());
  }
  run.off = static_cast<std::uint32_t>(schema_.names_.size());
  run.count = static_cast<std::uint32_t>(entries.size());
  schema_.names_.insert(schema_.names_.end(), entries.begin(), entries.end());
  return run;
}

[[nodiscard]] SchemaRun SchemaCompiler::compile_member_map(ValueView object, const char* keyword) {
  SchemaRun run;
  if (failed_) {
    return run;
  }
  if (!object.is_object()) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be an object of schemas");
    return run;
  }
  std::vector<MemberEntry> entries;
  for (const ValueView member : object) {
    MemberEntry entry;
    append_text(entry.key_off, entry.key_len, member.key());
    entry.schema = compile_schema(member);
    if (failed_) {
      return run;
    }
    entries.push_back(entry);
  }
  // Sorted here so the validator can binary-search large property maps.
  if (std::string_view(keyword) == "properties" && entries.size() > 1) {
    std::stable_sort(entries.begin(), entries.end(), [this](const MemberEntry& lhs, const MemberEntry& rhs) {
      return schema_.key(lhs) < schema_.key(rhs);
    });
  }
  run.off = static_cast<std::uint32_t>(schema_.members_.size());
  run.count = static_cast<std::uint32_t>(entries.size());
  schema_.members_.insert(schema_.members_.end(), entries.begin(), entries.end());
  return run;
}

// Dependent keyword maps stay unsorted: they are linear-scanned at validation
// time because the trigger list is short and the scan only runs for names that
// are actually present in the instance.
[[nodiscard]] SchemaRun SchemaCompiler::compile_dependent_names(ValueView object, const char* keyword) {
  SchemaRun run;
  if (failed_) {
    return run;
  }
  if (!object.is_object()) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be an object");
    return run;
  }
  std::vector<DependentEntry> entries;
  for (const ValueView member : object) {
    const SchemaRun names = compile_name_run(member, keyword);
    if (failed_) {
      return run;
    }
    DependentEntry entry;
    append_text(entry.key_off, entry.key_len, member.key());
    entry.run = names;
    entries.push_back(entry);
  }
  run.off = static_cast<std::uint32_t>(schema_.dependents_.size());
  run.count = static_cast<std::uint32_t>(entries.size());
  schema_.dependents_.insert(schema_.dependents_.end(), entries.begin(), entries.end());
  return run;
}

[[nodiscard]] SchemaRun SchemaCompiler::compile_dependent_schemas(ValueView object, const char* keyword) {
  SchemaRun run;
  if (failed_) {
    return run;
  }
  if (!object.is_object()) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be an object");
    return run;
  }
  std::vector<DependentEntry> entries;
  for (const ValueView member : object) {
    const SchemaId id = compile_schema(member);
    if (failed_) {
      return run;
    }
    DependentEntry entry;
    append_text(entry.key_off, entry.key_len, member.key());
    entry.run.off = static_cast<std::uint32_t>(schema_.subschemas_.size());
    entry.run.count = 1;
    schema_.subschemas_.push_back(id);
    entries.push_back(entry);
  }
  run.off = static_cast<std::uint32_t>(schema_.dependents_.size());
  run.count = static_cast<std::uint32_t>(entries.size());
  schema_.dependents_.insert(schema_.dependents_.end(), entries.begin(), entries.end());
  return run;
}

// text_ is one byte pool addressed by 32-bit (offset, length) pairs, which caps
// the whole graph's keyword and name text at 4 GiB; that is far above any real
// schema and keeps SchemaNode compact.
void SchemaCompiler::append_text(std::uint32_t& off, std::uint32_t& len, std::string_view value) {
  off = static_cast<std::uint32_t>(schema_.text_.size());
  len = static_cast<std::uint32_t>(value.size());
  schema_.text_.insert(schema_.text_.end(), value.begin(), value.end());
}

[[nodiscard]] bool SchemaCompiler::read_number(ValueView view, const char* keyword, NumberView& out_value) {
  if (!view.is_number()) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be a number");
    return false;
  }
  out_value = view.as_number();
  return true;
}

[[nodiscard]] bool SchemaCompiler::read_unsigned(ValueView view, const char* keyword, std::uint64_t& out_value) {
  if (!view.is_number()) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be a non-negative integer");
    return false;
  }
  const NumberView number = view.as_number();
  if (number.is_integer && number.is_unsigned) {
    out_value = number.as_unsigned;
    return true;
  }
  if (number.is_integer && number.as_signed < 0) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be a non-negative integer");
    return false;
  }
  if (number.is_integer) {
    out_value = static_cast<std::uint64_t>(number.as_signed);
    return true;
  }

  // The upper guard precedes the cast: converting exactly 2^64 or larger to
  // uint64 is undefined behaviour, even though the value is integral.
  const double value = number.as_real;
  if (!std::isfinite(value) || value < 0.0 || std::floor(value) != value || value >= 0x1p64) {
    fail(oascpp::schema::SchemaError::schema_invalid, std::string(keyword) + " must be a non-negative integer");
    return false;
  }
  out_value = static_cast<std::uint64_t>(value);
  return true;
}

// An unrecognised type name is a compile error rather than a zero bit: a zero
// would silently widen the schema to "any type" and turn a typo into a passing
// validation.
[[nodiscard]] bool SchemaCompiler::type_bit(std::string_view name, std::uint8_t& out_bit) {
  if (name == "null") {
    out_bit = type_bit_null;
    return true;
  }
  if (name == "boolean") {
    out_bit = type_bit_boolean;
    return true;
  }
  if (name == "object") {
    out_bit = type_bit_object;
    return true;
  }
  if (name == "array") {
    out_bit = type_bit_array;
    return true;
  }
  if (name == "number") {
    out_bit = type_bit_number;
    return true;
  }
  if (name == "string") {
    out_bit = type_bit_string;
    return true;
  }
  if (name == "integer") {
    out_bit = type_bit_integer;
    return true;
  }
  fail(oascpp::schema::SchemaError::schema_invalid, "unknown type name: " + std::string(name));
  return false;
}

void SchemaCompiler::fail(std::error_code code, std::string message) {
  // Keep the first failure: later keyword readers bail out immediately, so a
  // second error would usually be a cascade of the original problem.
  if (failed_) {
    return;
  }
  failed_ = true;
  error_code_ = code;
  error_message_ = std::move(message);
}

}  // namespace oascpp::schema
