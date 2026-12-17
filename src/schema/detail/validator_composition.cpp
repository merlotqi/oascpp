/**
 * @file validator_composition.cpp
 * @brief allOf / anyOf / oneOf / not / if-then-else, and enum/const equality.
 *
 * The branch applicators are annotation-transactional. Each branch is evaluated
 * with record_errors disabled and its annotations are kept only if it matched;
 * a failed branch is rolled back to its checkpoint. That is what makes
 * unevaluatedProperties correct: it must see exactly the annotations of the
 * branches that succeeded.
 *
 * anyOf keeps every matching branch (all of them may contribute annotations),
 * oneOf discards everything unless exactly one matched, and `not` always discards
 * its annotations because a matched `not` is a failure anyway.
 */

#include "validation_run.hpp"

namespace oascpp::schema {
namespace detail {

bool ValidationRun::check_composition(const SchemaNode& node, ValueView instance, bool record_errors) {
  // Branch errors are suppressed (record_errors == false) because a failing
  // branch of anyOf/oneOf is not an error in itself; only the aggregate failure
  // is reported, with the branch checkpoints handling the annotations.
  bool ok = true;
  if (has_keyword(node.present, Keyword::all_of)) {
    for (std::uint32_t index = 0; index < node.all_of.count; ++index) {
      ok = check(schema_.subschema_at(node.all_of, index), instance, record_errors) && ok;
    }
  }
  if (has_keyword(node.present, Keyword::any_of)) {
    // Every branch is evaluated: a later branch may still annotate properties
    // that a failing branch did not, and unevaluatedProperties depends on it.
    // A branch that could not be fully evaluated is indeterminate rather than
    // matched; one definite match makes the whole anyOf valid and discards
    // incompleteness contributed by speculative branches.
    const std::size_t incomplete_before = incomplete_count_;
    bool definite_match = false;
    bool indeterminate_match = false;
    for (std::uint32_t index = 0; index < node.any_of.count; ++index) {
      const std::size_t branch_checkpoint = annotations_.size();
      const std::size_t branch_incomplete_before = incomplete_count_;
      const bool matched = check(schema_.subschema_at(node.any_of, index), instance, false);
      const bool branch_incomplete = incomplete_count_ != branch_incomplete_before;
      if (matched && !branch_incomplete) {
        definite_match = true;
      } else if (matched) {
        indeterminate_match = true;
      } else {
        annotations_.resize(branch_checkpoint);
        incomplete_count_ = branch_incomplete_before;
      }
    }
    if (definite_match) {
      incomplete_count_ = incomplete_before;
    } else if (indeterminate_match) {
      incomplete_count_ = incomplete_before + 1;
    } else {
      incomplete_count_ = incomplete_before;
      add(record_errors, oascpp::schema::SchemaError::composition_any_of, "no anyOf branch matched");
      ok = false;
    }
  }
  if (has_keyword(node.present, Keyword::one_of)) {
    const std::size_t one_of_checkpoint = annotations_.size();
    const std::size_t incomplete_before = incomplete_count_;
    std::size_t matched = 0;
    std::size_t indeterminate = 0;
    for (std::uint32_t index = 0; index < node.one_of.count; ++index) {
      const std::size_t branch_checkpoint = annotations_.size();
      const std::size_t branch_incomplete_before = incomplete_count_;
      const bool branch_matched = check(schema_.subschema_at(node.one_of, index), instance, false);
      const bool branch_incomplete = incomplete_count_ != branch_incomplete_before;
      if (branch_matched && !branch_incomplete) {
        ++matched;
      } else if (branch_matched) {
        ++indeterminate;
      } else {
        annotations_.resize(branch_checkpoint);
        incomplete_count_ = branch_incomplete_before;
      }
    }
    if (matched > 1) {
      annotations_.resize(one_of_checkpoint);
      incomplete_count_ = incomplete_before;
      add(record_errors, oascpp::schema::SchemaError::composition_one_of, "exactly one oneOf branch must match");
      ok = false;
    } else if (matched == 0 && indeterminate == 0) {
      annotations_.resize(one_of_checkpoint);
      incomplete_count_ = incomplete_before;
      add(record_errors, oascpp::schema::SchemaError::composition_one_of, "exactly one oneOf branch must match");
      ok = false;
    } else if (matched == 1 && indeterminate == 0) {
      incomplete_count_ = incomplete_before;
    } else {
      // Either exactly one branch matched plus at least one indeterminate
      // branch, or none matched definitively while some are indeterminate:
      // the exact-match count is unknowable, so the verdict is incomplete.
      incomplete_count_ = incomplete_before + 1;
    }
  }
  if (has_keyword(node.present, Keyword::not_schema)) {
    const std::size_t not_checkpoint = annotations_.size();
    const std::size_t incomplete_before = incomplete_count_;
    const bool inner = check(node.not_schema, instance, false);
    const bool inner_incomplete = incomplete_count_ != incomplete_before;
    // `not` never contributes annotations, whichever way it resolves.
    annotations_.resize(not_checkpoint);
    if (!inner) {
      // A definite failure of the inner schema makes `not` definitely true;
      // incompleteness encountered inside the failed branch is irrelevant.
      incomplete_count_ = incomplete_before;
    } else if (inner_incomplete) {
      // Indeterminate inner result: `not` must be incomplete, never a false
      // "not branch matched" failure.
      incomplete_count_ = incomplete_before + 1;
    } else {
      add(record_errors, oascpp::schema::SchemaError::composition_not, "not branch matched");
      ok = false;
    }
  }
  if (has_keyword(node.present, Keyword::if_schema)) {
    const std::size_t if_checkpoint = annotations_.size();
    const std::size_t incomplete_before = incomplete_count_;
    const bool condition = check(node.if_schema, instance, false);
    const bool condition_incomplete = incomplete_count_ != incomplete_before;
    if (condition_incomplete) {
      // Without a definite condition neither then nor else is known to apply.
      annotations_.resize(if_checkpoint);
      incomplete_count_ = incomplete_before + 1;
    } else if (condition) {
      incomplete_count_ = incomplete_before;
      if (has_keyword(node.present, Keyword::then_schema)) {
        ok = check(node.then_schema, instance, record_errors) && ok;
      }
    } else {
      // A failing `if` leaves nothing behind for unevaluated* to see.
      incomplete_count_ = incomplete_before;
      annotations_.resize(if_checkpoint);
      if (has_keyword(node.present, Keyword::else_schema)) {
        ok = check(node.else_schema, instance, record_errors) && ok;
      }
    }
  }
  return ok;
}

// enum/const use deep_equal, not pointer or string equality: JSON equality is
// structural, and numeric cross-type equality means 1 matches 1.0.
bool ValidationRun::check_values(const SchemaNode& node, ValueView instance, bool record_errors) {
  bool ok = true;
  if (has_keyword(node.present, Keyword::enum_values)) {
    bool found = false;
    for (std::uint32_t index = 0; index < node.enum_values.count; ++index) {
      if (deep_equal(schema_.value_at(node.enum_values, index), instance)) {
        found = true;
        break;
      }
    }
    if (!found) {
      add(record_errors, oascpp::schema::SchemaError::enum_mismatch, "value is not one of the allowed values");
      ok = false;
    }
  }
  if (has_keyword(node.present, Keyword::const_value)) {
    if (!deep_equal(schema_.const_value(node), instance)) {
      add(record_errors, oascpp::schema::SchemaError::const_mismatch, "value does not match the constant");
      ok = false;
    }
  }
  return ok;
}

}  // namespace detail
}  // namespace oascpp::schema
