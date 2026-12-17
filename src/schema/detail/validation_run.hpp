/**
 * @file validation_run.hpp
 * @brief Per-call evaluation state for one validate()/evaluate() invocation.
 *
 * ValidationRun owns every mutable piece of a validation pass, which is what
 * keeps CompiledSchema immutable and shareable across threads. Nothing here is
 * reused between calls: construct, execute once, move the result out.
 *
 * The inline capacity of 32 on each SmallVector matches the recursion depth of
 * realistic API schemas, so a typical pass never touches the heap for its stacks.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <oascpp/detail/small_vector.hpp>
#include <oascpp/schema/output.hpp>
#include <oascpp/schema/validator.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::schema {
namespace detail {

[[nodiscard]] std::size_t utf8_length(std::string_view text) noexcept;

// Cold-path diagnostic formatters; called only when record_errors is true.
[[nodiscard]] std::string format_number(NumberView number);
[[nodiscard]] std::string format_type_mask(std::uint8_t types);

// Builds the Standard Output Format tree from one evaluation pass.
[[nodiscard]] OutputNode build_output_tree(const ValidationResult& result, const std::vector<Annotation>& annotations);

class ValidationRun {
 public:
  ValidationRun(const CompiledSchema& schema, const ValidationOptions& options);
  ValidationResult execute(SchemaId entry, ValueView instance);
  EvaluationResult execute_evaluate(SchemaId entry, ValueView instance);

 private:
  // One step of the instance location. Kept as a view into the instance document
  // so tracking the path allocates nothing; the pointer string is only built
  // when an annotation actually needs it.
  struct LocationToken {
    std::string_view key;
    std::size_t index = 0;
    bool is_index = false;
  };

  bool check(SchemaId id, ValueView instance, bool record_errors);
  bool check_node(const SchemaNode& node, ValueView instance, bool record_errors);
  bool type_matches(std::uint8_t types, ValueView instance) const;
  bool check_number(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_string(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_format(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_array(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_object(const SchemaNode& node, ValueView instance, bool record_errors,
                    bool& pattern_properties_unavailable);
  bool check_composition(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_values(const SchemaNode& node, ValueView instance, bool record_errors);
  [[nodiscard]] PatternMatchResult evaluate_pattern(RegexId id, std::string_view pattern,
                                                    std::string_view candidate) const;

  // Runs strictly after every other applicator on the node: unevaluated* needs
  // the complete annotation log of this node's subtree.
  bool check_unevaluated(const SchemaNode& node, ValueView instance, bool record_errors, std::size_t checkpoint,
                         bool pattern_properties_unavailable);
  bool check_unevaluated_properties(const SchemaNode& node, ValueView instance, bool record_errors,
                                    std::size_t checkpoint, bool pattern_properties_unavailable);
  bool check_unevaluated_items(const SchemaNode& node, ValueView instance, bool record_errors, std::size_t checkpoint);

  [[nodiscard]] SchemaId find_property(const SchemaRun& run, std::string_view key) const;
  [[nodiscard]] static std::uint32_t find_required_index(const CompiledSchema& schema, const SchemaRun& run,
                                                         std::string_view key) noexcept;
  [[nodiscard]] bool property_has_access_flag(const SchemaNode& node, std::string_view prop_name,
                                              std::string_view access_keyword) const noexcept;
  [[nodiscard]] bool schema_has_access_flag(SchemaId id, std::string_view access_keyword,
                                            std::size_t depth) const noexcept;
  bool check_member(SchemaId id, ValueView value, std::string_view name, bool record_errors);
  bool check_element(SchemaId id, ValueView value, std::size_t index, bool record_errors);
  void mark_incomplete() noexcept { ++incomplete_count_; }
  [[nodiscard]] ValueView make_string_view(std::string_view text);
  [[nodiscard]] bool is_multiple_of(NumberView value, NumberView divisor) const;
  void add(bool record_errors, std::error_code code, const char* message, std::string expected = {},
           std::string actual = {}, std::string_view keyword_override = {});

  // $dynamicRef dispatch: outermost resource first, then inward.
  [[nodiscard]] SchemaId resolve_dynamic_ref(const SchemaNode& node) const;

  // --- annotations --------------------------------------------------------

  // False only for the flag format on schemas without unevaluated* keywords.
  [[nodiscard]] bool collect_annotations() const noexcept;

  // True when access mode is active and the graph carries readOnly/writeOnly.
  [[nodiscard]] bool collect_access_annotations() const noexcept;

  void emit(std::string_view keyword, ValueView instance, AnnotationValue value);

  // Metadata / content keywords captured at compile time for this node.
  void emit_node_annotations(const SchemaNode& node, ValueView instance);

  [[nodiscard]] std::string current_instance_location() const;

  // Error paths are cold: the pointer is only walked when an error is actually
  // emitted, so the hot path never allocates for a schema location.
  [[nodiscard]] static ErrorPath make_schema_path(std::string_view pointer);

  const CompiledSchema& schema_;
  const ValidationOptions& options_;
  ValidationResult result_;
  // Number of unavailable evaluations encountered so far. Counted (not a flag)
  // so speculative composition branches can snapshot and roll back the count
  // without losing an enclosing incompleteness.
  std::size_t incomplete_count_ = 0;
  // (schema, instance) pairs on the current path only; popped on the way out.
  // A repeat is a recursive cycle and short-circuits to true.
  oascpp::detail::SmallVector<std::pair<SchemaId, std::uint32_t>, 32> active_;
  // Schema ids of the current path, innermost last. Drives error schema paths
  // and the keyword location of emitted annotations.
  oascpp::detail::SmallVector<SchemaId, 32> schema_stack_;
  // Resources entered on the current path, outermost first; $dynamicRef scans
  // this in that order. A resource is pushed once per contiguous run, so
  // sibling subschemas of the same resource do not duplicate entries.
  oascpp::detail::SmallVector<ResourceId, 32> dynamic_scope_;
  // Instance path as views into the caller's arena: pushing a token is a struct
  // copy, and the pointer string is materialised only when it is needed.
  oascpp::detail::SmallVector<LocationToken, 32> instance_tokens_;
  // Flat annotation log. Truncated to a checkpoint whenever a node fails, so a
  // failed branch leaves nothing behind for unevaluated* to read.
  std::vector<Annotation> annotations_;
  // Arenas for synthesised instances (currently only propertyNames names). Kept
  // until the run ends rather than freed after each check, because ValueViews into
  // them are passed down the recursion and proving that no view outlives the call
  // is more fragile than holding a small vector. Note that annotations emitted
  // while validating a scratch instance carry *its* arena index, which is a
  // different address space from the caller's.
  std::vector<std::unique_ptr<ParsedDocument>> scratch_;
  // Current recursion depth, mirroring active_.size(); compared against
  // options_.max_depth so a hostile schema reports an error instead of
  // overflowing the host stack.
  std::size_t depth_ = 0;
};

}  // namespace detail
}  // namespace oascpp::schema
