/**
 * @file validator_output.cpp
 * @brief Flat annotation log to oascpp's shallow detailed output tree.
 *
 * The log is flat by construction, so this is a regrouping pass, not a tree
 * walk: diagnostics become the root's error children and annotations become its
 * annotation children. This is a library-specific diagnostic representation,
 * not the Standard Output Format's hierarchical detailed or verbose forms. A
 * fully nested tree would need per-node parent links that the evaluator does
 * not keep, and verbose output is not currently supported.
 */

#include <utility>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {

OutputNode build_output_tree(const ValidationResult& result, const std::vector<Annotation>& annotations) {
  // The annotation log is flat (keywords and locations, no nesting), so the
  // detailed output is a single root with one child per diagnostic/annotation.
  // The root's validity mirrors the run: an incomplete run is not a pass.
  OutputNode root;
  root.valid = result.ok();

  for (const ValidationError& error : result.errors()) {
    OutputNode child;
    child.valid = false;
    child.keyword_location = error.schema_path.to_string();
    child.instance_location = error.instance_path.to_string();
    child.error = error.message;
    root.errors.push_back(std::move(child));
  }

  for (const Annotation& annotation : annotations) {
    OutputNode child;
    child.valid = true;
    child.keyword_location = annotation.keyword_location;
    child.absolute_keyword_location = annotation.absolute_keyword_location;
    child.instance_location = annotation.instance_location;
    child.annotation = annotation.value;
    root.annotations.push_back(std::move(child));
  }

  return root;
}

}  // namespace detail
}  // namespace oascpp::schema
