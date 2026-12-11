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
  bool check_array(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_object(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_composition(const SchemaNode& node, ValueView instance, bool record_errors);
  bool check_values(const SchemaNode& node, ValueView instance, bool record_errors);

  // Runs strictly after every other applicator on the node: unevaluated* needs
  // the complete annotation log of this node's subtree.
  bool check_unevaluated(const SchemaNode& node, ValueView instance, bool record_errors, std::size_t checkpoint);
  bool check_unevaluated_properties(const SchemaNode& node, ValueView instance, bool record_errors,
                                    std::size_t checkpoint);
  bool check_unevaluated_items(const SchemaNode& node, ValueView instance, bool record_errors, std::size_t checkpoint);

  [[nodiscard]] SchemaId find_property(const SchemaRun& run, std::string_view key) const;
  [[nodiscard]] bool property_has_access_flag(const SchemaNode& node, std::string_view prop_name,
                                              std::string_view access_keyword) const noexcept;
  bool check_member(SchemaId id, ValueView value, std::string_view name, bool record_errors);
  bool check_element(SchemaId id, ValueView value, std::size_t index, bool record_errors);
  [[nodiscard]] ValueView make_string_view(std::string_view text);
  [[nodiscard]] bool is_multiple_of(NumberView value, NumberView divisor) const;
  void add(bool record_errors, ErrorCode code, const char* message);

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
  oascpp::detail::SmallVector<std::pair<SchemaId, std::uint32_t>, 32> active_;
  oascpp::detail::SmallVector<SchemaId, 32> schema_stack_;
  oascpp::detail::SmallVector<ResourceId, 32> dynamic_scope_;
  oascpp::detail::SmallVector<LocationToken, 32> instance_tokens_;
  std::vector<Annotation> annotations_;
  std::vector<std::unique_ptr<ParsedDocument>> scratch_;
  std::size_t depth_ = 0;
};

}  // namespace detail
}  // namespace oascpp::schema
