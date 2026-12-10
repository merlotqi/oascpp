#include <utility>

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {

OutputNode build_output_tree(const ValidationResult& result, const std::vector<Annotation>& annotations) {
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
