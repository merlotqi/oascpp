/**
 * @file compiler.cpp
 * @brief Parses an ECMA-262 pattern and emits the bytecode of the built-in engine.
 *
 * Compilation runs in two phases: a recursive-descent parser builds a small syntax
 * tree, and a Thompson construction walks that tree emitting instructions. The split
 * matters for bounded repetition, because {m,n} has to emit its operand more than
 * once, which is only possible once the operand exists as a tree node rather than as
 * code already appended to the program.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <oascpp/regex/detail/compiler.hpp>
#include <oascpp/regex/detail/unicode_properties.hpp>
#include <string_view>
#include <utility>
#include <vector>

namespace oascpp::regex::detail {
namespace {

/** @brief Repeat bound that means "no upper bound". */
constexpr std::uint32_t k_unbounded = 0xFFFFFFFFu;

/** @brief Kinds of syntax tree node; one node covers one ECMA-262 term. */
enum class NodeKind : std::uint8_t {
  empty,
  character,
  character_class,
  any,
  assert_begin,
  assert_end,
  assert_word_boundary,
  assert_not_word_boundary,
  concat,
  alternate,
  repeat,
};

struct Node {
  NodeKind kind = NodeKind::empty;
  std::uint32_t value = 0;
  std::uint32_t min_repeat = 0;
  std::uint32_t max_repeat = 0;
  std::vector<std::uint32_t> children;
};

/** @brief True for the ASCII digits. */
bool is_ascii_digit(char character) noexcept { return character >= '0' && character <= '9'; }

/** @brief Value of one hexadecimal digit, or -1. */
int hex_value(char character) noexcept {
  if (character >= '0' && character <= '9') return character - '0';
  if (character >= 'a' && character <= 'f') return character - 'a' + 10;
  if (character >= 'A' && character <= 'F') return character - 'A' + 10;
  return -1;
}

/** @brief True when ECMA-262 unicode mode permits the character as an identity escape. */
bool is_identity_escape_character(char character) noexcept {
  switch (character) {
    case '^':
    case '$':
    case '\\':
    case '.':
    case '*':
    case '+':
    case '?':
    case '(':
    case ')':
    case '[':
    case ']':
    case '{':
    case '}':
    case '|':
    case '/':
      return true;
    default:
      return false;
  }
}

/** @brief One shared UTF-8 decoder, used for literals and for class members. */
std::uint32_t decode_utf8(std::string_view text, std::size_t& position) noexcept {
  const auto lead = static_cast<unsigned char>(text[position]);
  if (lead < 0x80) {
    ++position;
    return lead;
  }
  std::size_t trailing = 0;
  std::uint32_t code_point = 0;
  std::uint32_t minimum = 0;
  if ((lead & 0xE0) == 0xC0) {
    trailing = 1;
    minimum = 0x80u;
    code_point = lead & 0x1Fu;
  } else if ((lead & 0xF0) == 0xE0) {
    trailing = 2;
    minimum = 0x800u;
    code_point = lead & 0x0Fu;
  } else if ((lead & 0xF8) == 0xF0) {
    trailing = 3;
    minimum = 0x10000u;
    code_point = lead & 0x07u;
  } else {
    ++position;
    return 0xFFFDu;
  }
  if (position + trailing >= text.size()) {
    ++position;
    return 0xFFFDu;
  }
  for (std::size_t i = 1; i <= trailing; ++i) {
    const auto byte = static_cast<unsigned char>(text[position + i]);
    if ((byte & 0xC0) != 0x80) {
      ++position;
      return 0xFFFDu;
    }
    code_point = (code_point << 6) | (byte & 0x3Fu);
  }
  position += trailing + 1;
  if (code_point < minimum || code_point > max_code_point || (code_point >= 0xD800u && code_point <= 0xDFFFu)) {
    return 0xFFFDu;
  }
  return code_point;
}

/** @brief Appends every interval of table to the class. */
void append_property(RegexClass& character_class, const unicode::PropertyTable& table) {
  for (std::size_t i = 0; i < table.size; ++i) {
    character_class.ranges.push_back(table.ranges[i]);
  }
}

/** @brief Sorts and merges the intervals, then fills the ASCII bitmap from them. */
void normalise_class(RegexClass& character_class) {
  std::vector<RegexRange>& ranges = character_class.ranges;
  std::sort(ranges.begin(), ranges.end(), [](const RegexRange& left, const RegexRange& right) {
    return left.first < right.first || (left.first == right.first && left.last < right.last);
  });
  std::vector<RegexRange> merged;
  merged.reserve(ranges.size());
  for (const RegexRange& range : ranges) {
    if (!merged.empty() &&
        static_cast<std::uint64_t>(range.first) <= static_cast<std::uint64_t>(merged.back().last) + 1) {
      merged.back().last = std::max(merged.back().last, range.last);
    } else {
      merged.push_back(range);
    }
  }
  ranges = std::move(merged);
  character_class.ascii = {};
  for (const RegexRange& range : ranges) {
    for (std::uint32_t code_point = range.first; code_point <= range.last && code_point < 128u; ++code_point) {
      character_class.ascii[code_point >> 6] |= std::uint64_t{1} << (code_point & 63u);
    }
  }
}

/** @brief Replaces the class with its complement over the whole code space. */
void complement_class(RegexClass& character_class) {
  std::vector<RegexRange> result;
  result.reserve(character_class.ranges.size() + 1);
  std::uint64_t next = 0;
  for (const RegexRange& range : character_class.ranges) {
    if (range.first > next) {
      result.push_back(RegexRange{static_cast<std::uint32_t>(next), range.first - 1u});
    }
    next = static_cast<std::uint64_t>(range.last) + 1u;
  }
  if (next <= max_code_point) {
    result.push_back(RegexRange{static_cast<std::uint32_t>(next), max_code_point});
  }
  character_class.ranges = std::move(result);
}

/** @brief The whitespace set of ECMA-262 WhiteSpace and LineTerminator. */
void append_whitespace(RegexClass& character_class) {
  static constexpr RegexRange k_whitespace[] = {
      {0x0009, 0x000D}, {0x0020, 0x0020}, {0x00A0, 0x00A0}, {0x1680, 0x1680}, {0x2000, 0x200A},
      {0x2028, 0x2029}, {0x202F, 0x202F}, {0x205F, 0x205F}, {0x3000, 0x3000}, {0xFEFF, 0xFEFF},
  };
  for (const RegexRange& range : k_whitespace) {
    character_class.ranges.push_back(range);
  }
}

/** @brief The ASCII word set of ECMA-262 without the unicode flag. */
void append_word(RegexClass& character_class) {
  character_class.ranges.push_back(RegexRange{'0', '9'});
  character_class.ranges.push_back(RegexRange{'A', 'Z'});
  character_class.ranges.push_back(RegexRange{'_', '_'});
  character_class.ranges.push_back(RegexRange{'a', 'z'});
}

/** @brief The ASCII digit set of ECMA-262. */
void append_digit(RegexClass& character_class) { character_class.ranges.push_back(RegexRange{'0', '9'}); }

/**
 * @brief Parses a pattern into the node arena.
 *
 * Every failure records a byte offset and a static reason, so the caller can report
 * where a hostile or malformed schema broke. The unsupported flag separates "this
 * text is not a pattern" from "this text is a pattern this engine declines to
 * implement", which changes what the schema compiler does with it.
 */
class Parser {
 public:
  Parser(std::string_view pattern, std::vector<Node>& nodes, std::vector<RegexClass>& classes)
      : pattern_(pattern), nodes_(nodes), classes_(classes) {}

  bool parse(std::uint32_t& root) {
    if (!parse_alternation(root)) {
      return false;
    }
    if (position_ != pattern_.size()) {
      return fail(position_, "unexpected character");
    }
    return true;
  }

  [[nodiscard]] std::size_t error_offset() const noexcept { return error_offset_; }
  [[nodiscard]] const char* error_reason() const noexcept { return error_reason_; }
  [[nodiscard]] bool unsupported() const noexcept { return unsupported_; }

 private:
  [[nodiscard]] bool at_end() const noexcept { return position_ >= pattern_.size(); }
  [[nodiscard]] char peek(std::size_t ahead = 0) const noexcept {
    return position_ + ahead < pattern_.size() ? pattern_[position_ + ahead] : '\0';
  }

  [[nodiscard]] bool looks_like_braced_quantifier() const noexcept {
    if (peek() != '{') {
      return false;
    }
    std::size_t cursor = position_ + 1;
    std::size_t digits = 0;
    while (cursor < pattern_.size() && is_ascii_digit(pattern_[cursor])) {
      ++cursor;
      ++digits;
    }
    if (digits == 0) {
      return false;
    }
    if (cursor < pattern_.size() && pattern_[cursor] == '}') {
      return true;
    }
    if (cursor >= pattern_.size() || pattern_[cursor] != ',') {
      return false;
    }
    ++cursor;
    if (cursor < pattern_.size() && pattern_[cursor] == '}') {
      return true;
    }
    digits = 0;
    while (cursor < pattern_.size() && is_ascii_digit(pattern_[cursor])) {
      ++cursor;
      ++digits;
    }
    return digits != 0 && cursor < pattern_.size() && pattern_[cursor] == '}';
  }

  bool fail(std::size_t offset, const char* reason) {
    // A hard syntax error overrides any earlier soft "unsupported construct"
    // marker: the pattern is invalid, not merely unsupported.
    unsupported_ = false;
    error_offset_ = offset;
    error_reason_ = reason;
    return false;
  }

  bool fail_unsupported(std::size_t offset, const char* reason) {
    static_cast<void>(fail(offset, reason));
    unsupported_ = true;
    return false;
  }

  bool make_node(NodeKind kind, std::uint32_t& out, std::vector<std::uint32_t> children = {}) {
    if (nodes_.size() >= max_regex_nodes) {
      return fail_unsupported(position_, "pattern exceeds the syntax-tree budget of the built-in engine");
    }
    Node node;
    node.kind = kind;
    node.children = std::move(children);
    nodes_.push_back(std::move(node));
    out = static_cast<std::uint32_t>(nodes_.size() - 1);
    return true;
  }

  bool make_class_node(RegexClass character_class, std::uint32_t& out) {
    normalise_class(character_class);
    classes_.push_back(std::move(character_class));
    if (!make_node(NodeKind::character_class, out)) {
      return false;
    }
    nodes_.back().value = static_cast<std::uint32_t>(classes_.size() - 1);
    return true;
  }

  bool make_character_node(std::uint32_t code_point, std::uint32_t& out) {
    if (!make_node(NodeKind::character, out)) {
      return false;
    }
    nodes_.back().value = code_point;
    return true;
  }

  bool parse_alternation(std::uint32_t& out) {
    std::vector<std::uint32_t> branches;
    std::uint32_t branch = 0;
    if (!parse_sequence(branch)) {
      return false;
    }
    branches.push_back(branch);
    while (!at_end() && peek() == '|') {
      ++position_;
      if (!parse_sequence(branch)) {
        return false;
      }
      branches.push_back(branch);
    }
    if (branches.size() == 1) {
      out = branches.front();
      return true;
    }
    // The emitter represents alternation as a binary split. Fold longer alternations
    // from right to left so every expression has the same executable shape.
    out = branches.back();
    for (std::size_t index = branches.size() - 1; index > 0; --index) {
      if (!make_node(NodeKind::alternate, out, {branches[index - 1], out})) {
        return false;
      }
    }
    return true;
  }

  bool parse_sequence(std::uint32_t& out) {
    std::vector<std::uint32_t> terms;
    while (!at_end() && peek() != '|' && peek() != ')') {
      std::uint32_t atom = 0;
      bool quantifiable = false;
      if (!parse_atom(atom, quantifiable)) {
        return false;
      }
      std::uint32_t quantified = 0;
      if (quantifiable) {
        if (!parse_quantifier(atom, quantified)) {
          return false;
        }
      } else {
        quantified = atom;
      }
      terms.push_back(quantified);
    }
    if (terms.empty()) {
      return make_node(NodeKind::empty, out);
    } else if (terms.size() == 1) {
      out = terms.front();
    }
    return terms.size() == 1 || make_node(NodeKind::concat, out, std::move(terms));
  }

  bool parse_atom(std::uint32_t& out, bool& quantifiable) {
    if (at_end()) {
      return fail(position_, "unexpected end of pattern");
    }
    quantifiable = true;
    const char character = peek();
    switch (character) {
      case '(':
        return parse_group(out);
      case '[':
        return parse_class(out);
      case '.':
        ++position_;
        return make_node(NodeKind::any, out);
      case '^':
        ++position_;
        quantifiable = false;
        return make_node(NodeKind::assert_begin, out);
      case '$':
        ++position_;
        quantifiable = false;
        return make_node(NodeKind::assert_end, out);
      case '\\':
        return parse_escape_atom(out, quantifiable);
      case '*':
      case '+':
      case '?':
        return fail(position_, "nothing to repeat");
      case '{':
        if (looks_like_braced_quantifier()) {
          return fail(position_, "nothing to repeat");
        }
        break;
      case ')':
        return fail(position_, "unmatched parenthesis");
      default:
        break;
    }
    // A brace or a bracket that does not open a construct is a literal, which is the
    // lenient reading ECMA-262 gives patterns written before it required escapes.
    return make_character_node(decode_utf8(pattern_, position_), out);
  }

  bool parse_group(std::uint32_t& out) {
    if (group_depth_ >= max_regex_depth) {
      return fail_unsupported(position_, "group nesting exceeds the built-in engine budget");
    }
    ++group_depth_;
    const bool parsed = parse_group_contents(out);
    --group_depth_;
    return parsed;
  }

  bool parse_group_contents(std::uint32_t& out) {
    const std::size_t open = position_++;
    if (!at_end() && peek() == '?') {
      ++position_;
      if (at_end()) {
        return fail(open, "unterminated group");
      }
      const char kind = peek();
      if (kind == ':') {
        ++position_;
      } else if (kind == '=' || kind == '!') {
        // Valid ECMA-262 syntax the engine cannot execute. Keep parsing the
        // group body so an unclosed `(?=` still reports invalid, not unsupported.
        if (error_reason_[0] == '\0') {
          error_offset_ = position_;
          error_reason_ = "lookahead is not supported by the built-in engine";
        }
        unsupported_ = true;
        ++position_;
      } else if (kind == '<') {
        if (peek(1) == '=' || peek(1) == '!') {
          if (error_reason_[0] == '\0') {
            error_offset_ = position_;
            error_reason_ = "lookbehind is not supported by the built-in engine";
          }
          unsupported_ = true;
          position_ += 2;
          goto parse_group_body;
        }
        position_ += 1;
        const std::size_t name_start = position_;
        while (!at_end() && peek() != '>') {
          ++position_;
        }
        if (at_end()) {
          return fail(open, "unterminated group name");
        }
        const std::string_view name = pattern_.substr(name_start, position_ - name_start);
        if (name.empty()) {
          return fail(name_start, "empty group name");
        }
        const auto first = static_cast<unsigned char>(name.front());
        const bool first_is_ascii =
            (first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') || first == '_' || first == '$';
        if (first >= 0x80u || name.find('\\') != std::string_view::npos) {
          return fail_unsupported(name_start, "Unicode group names are not supported by the built-in engine");
        }
        if (!first_is_ascii) {
          return fail(name_start, "invalid group name");
        }
        for (std::size_t index = 1; index < name.size(); ++index) {
          const auto character = static_cast<unsigned char>(name[index]);
          const bool valid = (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
                             (character >= '0' && character <= '9') || character == '_' || character == '$';
          if (character >= 0x80u) {
            return fail_unsupported(name_start, "Unicode group names are not supported by the built-in engine");
          }
          if (!valid) {
            return fail(name_start, "invalid group name");
          }
        }
        ++position_;
      } else {
        return fail(position_, "unknown group kind");
      }
    }
  parse_group_body:
    std::uint32_t inner = 0;
    if (!parse_alternation(inner)) {
      return false;
    }
    if (at_end() || peek() != ')') {
      return fail(open, "unterminated group");
    }
    ++position_;
    // Captures are compiled as plain groups: a schema match never reports positions.
    out = inner;
    return true;
  }

  bool parse_class(std::uint32_t& out) {
    const std::size_t open = position_++;
    RegexClass character_class;
    bool negated = false;
    if (!at_end() && peek() == '^') {
      negated = true;
      ++position_;
    }
    for (;;) {
      if (at_end()) {
        return fail(open, "unterminated character class");
      }
      if (peek() == ']') {
        ++position_;
        break;
      }
      if (!parse_class_item(character_class)) {
        return false;
      }
      if (character_class.ranges.size() > max_regex_class_ranges) {
        return fail_unsupported(open, "character class exceeds the built-in engine budget");
      }
    }
    if (negated) {
      normalise_class(character_class);
      complement_class(character_class);
    }
    return make_class_node(std::move(character_class), out);
  }

  bool parse_class_item(RegexClass& character_class) {
    std::uint32_t low = 0;
    bool is_single = false;
    if (!parse_class_atom(low, is_single, character_class)) {
      return false;
    }
    if (!is_single) {
      return true;
    }
    // A '-' forms a range only when a member follows it inside the class.
    if (peek() == '-' && peek(1) != ']' && peek(1) != '\0') {
      ++position_;
      std::uint32_t high = 0;
      bool high_is_single = false;
      if (!parse_class_atom(high, high_is_single, character_class)) {
        return false;
      }
      if (!high_is_single) {
        return fail(position_, "character class escape cannot end a range");
      }
      if (low > high) {
        return fail(position_, "character class range is out of order");
      }
      character_class.ranges.push_back(RegexRange{low, high});
      return true;
    }
    character_class.ranges.push_back(RegexRange{low, low});
    return true;
  }

  /**
   * @brief Parses one class member.
   *
   * Escapes that denote a whole set (d w s and the property escapes) contribute all
   * their intervals and report is_single as false, because they cannot be either end
   * of a range.
   */
  bool parse_class_atom(std::uint32_t& code_point, bool& is_single, RegexClass& character_class) {
    if (at_end()) {
      return fail(position_, "unterminated character class");
    }
    if (peek() == '\\') {
      ++position_;
      if (at_end()) {
        return fail(position_, "trailing backslash");
      }
      const char escape = peek();
      if (escape == 'd' || escape == 'D' || escape == 'w' || escape == 'W' || escape == 's' || escape == 'S') {
        ++position_;
        RegexClass set;
        if (escape == 'd' || escape == 'D') {
          append_digit(set);
        } else if (escape == 'w' || escape == 'W') {
          append_word(set);
        } else {
          append_whitespace(set);
        }
        normalise_class(set);
        if (escape == 'D' || escape == 'W' || escape == 'S') {
          complement_class(set);
        }
        for (const RegexRange& range : set.ranges) {
          character_class.ranges.push_back(range);
        }
        is_single = false;
        return true;
      }
      if (escape == 'p' || escape == 'P') {
        ++position_;
        RegexClass set;
        if (!parse_property(escape == 'P', set)) {
          return false;
        }
        for (const RegexRange& range : set.ranges) {
          character_class.ranges.push_back(range);
        }
        is_single = false;
        return true;
      }
      if (escape == 'b') {
        ++position_;
        code_point = 0x08u;
        is_single = true;
        return true;
      }
      if (escape == '-') {
        ++position_;
        code_point = static_cast<std::uint32_t>('-');
        is_single = true;
        return true;
      }
      if (!parse_character_escape(code_point, true)) {
        return false;
      }
      is_single = true;
      return true;
    }
    code_point = decode_utf8(pattern_, position_);
    is_single = true;
    return true;
  }

  bool parse_property(bool negated, RegexClass& out) {
    const std::size_t name_start = position_;
    if (at_end() || peek() != '{') {
      return fail(position_, "unicode property escape needs braces");
    }
    const std::size_t open = position_++;
    while (!at_end() && peek() != '}') {
      ++position_;
    }
    if (at_end()) {
      return fail(open, "unterminated unicode property escape");
    }
    const std::string_view name = pattern_.substr(name_start + 1, position_ - name_start - 1);
    ++position_;
    if (name.empty()) {
      return fail(name_start, "empty unicode property name");
    }
    if (name.find('=') != std::string_view::npos) {
      return fail_unsupported(name_start, "only General_Category unicode properties are supported");
    }
    const unicode::PropertyTable* table = unicode::find_property(name);
    if (table == nullptr) {
      return fail(name_start, "unknown unicode property");
    }
    append_property(out, *table);
    normalise_class(out);
    if (negated) {
      complement_class(out);
    }
    return true;
  }

  bool parse_escape_atom(std::uint32_t& out, bool& quantifiable) {
    quantifiable = true;
    ++position_;
    if (at_end()) {
      return fail(position_, "trailing backslash");
    }
    const char escape = peek();
    if (escape == 'b') {
      ++position_;
      quantifiable = false;
      return make_node(NodeKind::assert_word_boundary, out);
    }
    if (escape == 'B') {
      ++position_;
      quantifiable = false;
      return make_node(NodeKind::assert_not_word_boundary, out);
    }
    RegexClass set;
    if (escape == 'd' || escape == 'D') {
      append_digit(set);
    } else if (escape == 'w' || escape == 'W') {
      append_word(set);
    } else if (escape == 's' || escape == 'S') {
      append_whitespace(set);
    } else if (escape == 'p' || escape == 'P') {
      ++position_;
      RegexClass property;
      if (!parse_property(escape == 'P', property)) {
        return false;
      }
      return make_class_node(std::move(property), out);
    } else {
      std::uint32_t code_point = 0;
      if (!parse_character_escape(code_point, false)) {
        return false;
      }
      return make_character_node(code_point, out);
    }
    ++position_;
    normalise_class(set);
    if (escape == 'D' || escape == 'W' || escape == 'S') {
      complement_class(set);
    }
    return make_class_node(std::move(set), out);
  }

  bool parse_character_escape(std::uint32_t& out, bool in_class) {
    if (at_end()) {
      return fail(position_, "trailing backslash");
    }
    const char escape = peek();
    switch (escape) {
      case 'f':
        ++position_;
        out = 0x0Cu;
        return true;
      case 'n':
        ++position_;
        out = 0x0Au;
        return true;
      case 'r':
        ++position_;
        out = 0x0Du;
        return true;
      case 't':
        ++position_;
        out = 0x09u;
        return true;
      case 'v':
        ++position_;
        out = 0x0Bu;
        return true;
      case '0': {
        ++position_;
        if (!at_end() && is_ascii_digit(peek())) {
          return fail(position_, "octal escapes are not supported");
        }
        out = 0;
        return true;
      }
      case 'c': {
        ++position_;
        if (at_end()) {
          return fail(position_, "incomplete control escape");
        }
        const char letter = peek();
        const bool is_letter = (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z');
        if (!is_letter) {
          return fail(position_, "control escape needs a letter");
        }
        ++position_;
        out = static_cast<std::uint32_t>(static_cast<unsigned char>(letter) & 0x1Fu);
        return true;
      }
      case 'x':
        ++position_;
        return parse_hexadecimal(2, out);
      case 'u':
        ++position_;
        if (!at_end() && peek() == '{') {
          const std::size_t open = position_++;
          std::uint32_t code_point = 0;
          std::size_t digits = 0;
          while (!at_end() && peek() != '}') {
            const int digit = hex_value(peek());
            if (digit < 0) {
              return fail(position_, "invalid hexadecimal escape");
            }
            code_point = code_point * 16u + static_cast<std::uint32_t>(digit);
            if (code_point > max_code_point) {
              return fail(position_, "unicode code point is out of range");
            }
            ++position_;
            ++digits;
          }
          if (digits == 0) {
            return fail(open, "empty unicode code point escape");
          }
          if (at_end()) {
            return fail(open, "unterminated unicode code point escape");
          }
          ++position_;
          if (error_reason_[0] == '\0') {
            error_offset_ = open;
            error_reason_ = "code point escapes are not supported by the built-in engine";
          }
          unsupported_ = true;
          out = code_point;
          return true;
        }
        {
          std::uint32_t first = 0;
          if (!parse_hexadecimal(4, first)) {
            return false;
          }
          if (first >= 0xD800u && first <= 0xDBFFu) {
            const std::size_t surrogate_end = position_;
            if (peek() != '\\' || peek(1) != 'u') {
              return fail_unsupported(surrogate_end, "isolated high surrogate is not supported by the built-in engine");
            }
            position_ += 2;
            std::uint32_t second = 0;
            if (!parse_hexadecimal(4, second)) {
              return false;
            }
            if (second < 0xDC00u || second > 0xDFFFu) {
              return fail_unsupported(surrogate_end, "high surrogate must be followed by a low surrogate escape");
            }
            out = 0x10000u + ((first - 0xD800u) << 10) + (second - 0xDC00u);
            return true;
          }
          if (first >= 0xDC00u && first <= 0xDFFFu) {
            return fail_unsupported(position_ - 4, "isolated low surrogate is not supported by the built-in engine");
          }
          out = first;
          return true;
        }
      case 'k':
        return fail_unsupported(position_, "named backreferences are not supported by the built-in engine");
      default:
        break;
    }
    if (escape == '8' || escape == '9') {
      return fail(position_, "invalid escape");
    }
    if (escape >= '1' && escape <= '9') {
      return fail_unsupported(position_, "backreferences are not supported by the built-in engine");
    }
    if (!is_identity_escape_character(escape) && !(in_class && escape == '-')) {
      return fail(position_, "invalid identity escape in unicode mode");
    }
    out = decode_utf8(pattern_, position_);
    return true;
  }

  bool parse_hexadecimal(std::size_t digits, std::uint32_t& out) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < digits; ++i) {
      if (at_end()) {
        return fail(position_, "truncated hexadecimal escape");
      }
      const int digit = hex_value(peek());
      if (digit < 0) {
        return fail(position_, "invalid hexadecimal escape");
      }
      value = (value << 4) | static_cast<std::uint32_t>(digit);
      ++position_;
    }
    out = value;
    return true;
  }

  bool parse_quantifier(std::uint32_t atom, std::uint32_t& out) {
    if (at_end()) {
      out = atom;
      return true;
    }
    const std::size_t start = position_;
    std::uint32_t minimum = 0;
    std::uint32_t maximum = 0;
    const char character = peek();
    if (character == '*') {
      minimum = 0;
      maximum = k_unbounded;
      ++position_;
    } else if (character == '+') {
      minimum = 1;
      maximum = k_unbounded;
      ++position_;
    } else if (character == '?') {
      minimum = 0;
      maximum = 1;
      ++position_;
    } else if (character == '{') {
      std::size_t saved = position_;
      ++position_;
      std::uint64_t minimum_wide = 0;
      std::uint64_t maximum_wide = 0;
      bool overflow = false;
      if (!read_decimal(minimum_wide, overflow)) {
        position_ = saved;
        out = atom;
        return true;
      }
      maximum_wide = minimum_wide;
      bool unbounded = false;
      if (peek() == ',') {
        ++position_;
        if (peek() == '}') {
          unbounded = true;
        } else if (!read_decimal(maximum_wide, overflow)) {
          position_ = saved;
          out = atom;
          return true;
        }
      }
      if (peek() != '}') {
        position_ = saved;
        out = atom;
        return true;
      }
      ++position_;
      if (overflow) {
        return fail(saved, "quantifier value is too large");
      }
      if (!unbounded && minimum_wide > maximum_wide) {
        return fail(saved, "quantifier bounds are out of order");
      }
      if (minimum_wide > 0xFFFFFFFEu || (!unbounded && maximum_wide > 0xFFFFFFFEu)) {
        return fail_unsupported(saved, "quantifier value exceeds the built-in engine limit");
      }
      minimum = static_cast<std::uint32_t>(minimum_wide);
      maximum = unbounded ? k_unbounded : static_cast<std::uint32_t>(maximum_wide);
    } else {
      out = atom;
      return true;
    }
    if (!at_end() && (peek() == '?' || peek() == '+')) {
      // Laziness changes which match is reported, never whether one exists, so the
      // engine compiles both forms alike and ignores the suffix.
      const char suffix = peek();
      ++position_;
      if (suffix == '+') {
        return fail(position_ - 1, "possessive quantifiers are not part of ECMA-262");
      }
    }
    if (!at_end() && (peek() == '*' || peek() == '+' || peek() == '?' ||
                      (peek() == '{' && looks_like_braced_quantifier()))) {
      return fail(position_, "nothing to repeat");
    }
    if (!make_node(NodeKind::repeat, out, {atom})) {
      return false;
    }
    nodes_.back().min_repeat = minimum;
    nodes_.back().max_repeat = maximum;
    (void)start;
    return true;
  }

  bool read_decimal(std::uint64_t& value, bool& overflow) {
    std::size_t digits = 0;
    std::uint64_t total = 0;
    while (!at_end() && is_ascii_digit(peek())) {
      if (!overflow) {
        const std::uint64_t digit = static_cast<std::uint64_t>(peek() - '0');
        if (total > (std::numeric_limits<std::uint64_t>::max() - digit) / 10u) {
          overflow = true;
        } else {
          total = total * 10u + digit;
        }
      }
      ++position_;
      ++digits;
    }
    value = total;
    return digits > 0;
  }

  std::string_view pattern_;
  std::vector<Node>& nodes_;
  std::vector<RegexClass>& classes_;
  std::size_t position_ = 0;
  std::size_t group_depth_ = 0;
  std::size_t error_offset_ = 0;
  const char* error_reason_ = "";
  bool unsupported_ = false;
};

/** @brief One instruction slot that still needs its continuation filled in. */
struct Patch {
  std::uint32_t index = 0;
  bool second = false;
};

/**
 * @brief A partially emitted fragment.
 *
 * falls_through means control leaves the fragment at the instruction that will be
 * emitted next, which is how a consumer appends without emitting a jump. patches are
 * the explicit slots (split and jump operands) that still need a target.
 */
struct Fragment {
  bool empty = true;
  std::uint32_t start = 0;
  std::vector<Patch> patches;
  bool falls_through = false;
};

/** @brief Emits instructions for one syntax tree. */
class Emitter {
 public:
  Emitter(const std::vector<Node>& nodes, RegexProgram& program) : nodes_(nodes), program_(program) {}

  bool emit(std::uint32_t root, Fragment& out) { return emit_node(root, out); }

  [[nodiscard]] bool overflowed() const noexcept { return overflowed_; }

  void patch(const Fragment& fragment, std::uint32_t target) {
    for (const Patch& slot : fragment.patches) {
      if (slot.second) {
        program_.code[slot.index].b = target;
      } else {
        program_.code[slot.index].a = target;
      }
    }
  }

 private:
  std::uint32_t emit_insn(RegexOp op, std::uint32_t a, std::uint32_t b, std::uint32_t arg) {
    RegexInsn insn;
    insn.op = op;
    insn.a = a;
    insn.b = b;
    insn.arg = arg;
    program_.code.push_back(insn);
    if (program_.code.size() > max_regex_instructions) {
      overflowed_ = true;
    }
    return static_cast<std::uint32_t>(program_.code.size() - 1);
  }

  bool emit_node(std::uint32_t index, Fragment& out);

  bool emit_concat(std::uint32_t index, Fragment& out);

  bool emit_alternate(std::uint32_t index, Fragment& out);

  bool emit_repeat(std::uint32_t index, Fragment& out);

  bool emit_star(std::uint32_t child, Fragment& out);

  bool emit_optional(std::uint32_t child, Fragment& out);

  static void merge(Fragment& left, Fragment&& right) {
    if (right.empty) {
      return;
    }
    if (left.empty) {
      left = std::move(right);
      return;
    }
    left.patches = std::move(right.patches);
    left.falls_through = right.falls_through;
  }

  const std::vector<Node>& nodes_;
  RegexProgram& program_;
  std::size_t compile_steps_ = 0;
  bool overflowed_ = false;
};

bool Emitter::emit_node(std::uint32_t index, Fragment& out) {
  if (compile_steps_ >= max_regex_compile_steps) {
    overflowed_ = true;
    return false;
  }
  ++compile_steps_;
  const Node& node = nodes_[index];
  switch (node.kind) {
    case NodeKind::empty:
      out = Fragment{};
      out.falls_through = true;
      return true;
    case NodeKind::character: {
      const std::uint32_t instruction = emit_insn(RegexOp::character, 0, 0, node.value);
      out = Fragment{};
      out.empty = false;
      out.start = instruction;
      out.falls_through = true;
      return true;
    }
    case NodeKind::character_class: {
      const std::uint32_t instruction = emit_insn(RegexOp::character_class, 0, 0, node.value);
      out = Fragment{};
      out.empty = false;
      out.start = instruction;
      out.falls_through = true;
      return true;
    }
    case NodeKind::any: {
      const std::uint32_t instruction = emit_insn(RegexOp::any, 0, 0, 0);
      out = Fragment{};
      out.empty = false;
      out.start = instruction;
      out.falls_through = true;
      return true;
    }
    case NodeKind::assert_begin:
    case NodeKind::assert_end:
    case NodeKind::assert_word_boundary:
    case NodeKind::assert_not_word_boundary: {
      RegexOp op = RegexOp::assert_begin;
      switch (node.kind) {
        case NodeKind::assert_begin:
          op = RegexOp::assert_begin;
          break;
        case NodeKind::assert_end:
          op = RegexOp::assert_end;
          break;
        case NodeKind::assert_word_boundary:
          op = RegexOp::assert_word_boundary;
          break;
        default:
          op = RegexOp::assert_not_word_boundary;
          break;
      }
      const std::uint32_t instruction = emit_insn(op, 0, 0, 0);
      out = Fragment{};
      out.empty = false;
      out.start = instruction;
      out.falls_through = true;
      return true;
    }
    case NodeKind::concat:
      return emit_concat(index, out);
    case NodeKind::alternate:
      return emit_alternate(index, out);
    case NodeKind::repeat:
      return emit_repeat(index, out);
  }
  return false;
}

bool Emitter::emit_concat(std::uint32_t index, Fragment& out) {
  Fragment result;
  for (const std::uint32_t child : nodes_[index].children) {
    Fragment piece;
    if (!emit_node(child, piece)) {
      return false;
    }
    if (overflowed_) {
      return false;
    }
    if (piece.empty) {
      continue;
    }
    if (!result.empty) {
      patch(result, piece.start);
    }
    merge(result, std::move(piece));
  }
  out = std::move(result);
  return true;
}

bool Emitter::emit_alternate(std::uint32_t index, Fragment& out) {
  if (nodes_[index].children.size() != 2) {
    return false;
  }
  const std::uint32_t split = emit_insn(RegexOp::split, 0, 0, 0);
  Fragment left;
  if (!emit_node(nodes_[index].children[0], left)) {
    return false;
  }
  if (overflowed_) {
    return false;
  }
  const std::uint32_t jump = emit_insn(RegexOp::jump, 0, 0, 0);
  // A left branch that falls through lands on the jump; one that ends in patch slots
  // needs those slots pointed at it.
  patch(left, jump);
  if (!left.empty) {
    program_.code[split].a = left.start;
  } else {
    program_.code[split].a = jump;
  }
  // The right branch is laid out here, so the split must target it before it exists.
  program_.code[split].b = static_cast<std::uint32_t>(program_.code.size());
  Fragment right;
  if (!emit_node(nodes_[index].children[1], right)) {
    return false;
  }
  if (overflowed_) {
    return false;
  }
  program_.code[jump].a = static_cast<std::uint32_t>(program_.code.size());
  Fragment result;
  result.empty = false;
  result.start = split;
  // The left branch always leaves through `jump`, so its target is an exit
  // slot just like the right branch's pending patches. Keeping it in `patches`
  // lets an enclosing repetition redirect both branches back to its split.
  result.patches.push_back(Patch{jump, false});
  for (const Patch& slot : right.patches) {
    result.patches.push_back(slot);
  }
  result.falls_through = right.falls_through;
  out = std::move(result);
  return true;
}

bool Emitter::emit_star(std::uint32_t child, Fragment& out) {
  const std::uint32_t split = emit_insn(RegexOp::split, 0, 0, 0);
  Fragment body;
  if (!emit_node(child, body)) {
    return false;
  }
  if (overflowed_) {
    return false;
  }
  if (body.empty) {
    Fragment result;
    result.empty = false;
    result.start = split;
    result.patches.push_back(Patch{split, false});
    result.patches.push_back(Patch{split, true});
    out = std::move(result);
    return true;
  }
  program_.code[split].a = body.start;
  if (body.falls_through) {
    emit_insn(RegexOp::jump, split, 0, 0);
  }
  patch(body, split);
  Fragment result;
  result.empty = false;
  result.start = split;
  result.patches.push_back(Patch{split, true});
  out = std::move(result);
  return true;
}

bool Emitter::emit_optional(std::uint32_t child, Fragment& out) {
  const std::uint32_t split = emit_insn(RegexOp::split, 0, 0, 0);
  Fragment body;
  if (!emit_node(child, body)) {
    return false;
  }
  if (overflowed_) {
    return false;
  }
  if (body.empty) {
    Fragment result;
    result.empty = false;
    result.start = split;
    result.patches.push_back(Patch{split, false});
    result.patches.push_back(Patch{split, true});
    out = std::move(result);
    return true;
  }
  program_.code[split].a = body.start;
  Fragment result;
  result.empty = false;
  result.start = split;
  result.patches.push_back(Patch{split, true});
  for (const Patch& slot : body.patches) {
    result.patches.push_back(slot);
  }
  result.falls_through = body.falls_through;
  out = std::move(result);
  return true;
}

bool Emitter::emit_repeat(std::uint32_t index, Fragment& out) {
  const Node& node = nodes_[index];
  const std::uint32_t child = node.children.front();
  Fragment result;
  bool child_is_empty = false;
  for (std::uint32_t copy = 0; copy < node.min_repeat; ++copy) {
    if (copy != 0 && child_is_empty) {
      break;
    }
    Fragment piece;
    if (!emit_node(child, piece)) {
      return false;
    }
    if (overflowed_) {
      return false;
    }
    child_is_empty = piece.empty;
    if (piece.empty) {
      continue;
    }
    if (!result.empty) {
      patch(result, piece.start);
    }
    merge(result, std::move(piece));
  }
  if (node.max_repeat == k_unbounded) {
    Fragment tail;
    if (!emit_star(child, tail)) {
      return false;
    }
    if (!result.empty) {
      patch(result, tail.start);
    }
    merge(result, std::move(tail));
  } else {
    child_is_empty = false;
    for (std::uint32_t copy = node.min_repeat; copy < node.max_repeat; ++copy) {
      if (copy != node.min_repeat && child_is_empty) {
        break;
      }
      Fragment piece;
      if (!emit_optional(child, piece)) {
        return false;
      }
      if (overflowed_) {
        return false;
      }
      child_is_empty = piece.empty;
      if (piece.empty) {
        continue;
      }
      if (!result.empty) {
        patch(result, piece.start);
      }
      merge(result, std::move(piece));
    }
  }
  out = std::move(result);
  return true;
}

/** @brief Fewest code points a match of node can consume. */
std::uint64_t minimum_length(const std::vector<Node>& nodes, std::uint32_t index) {
  constexpr std::uint64_t cap = static_cast<std::uint64_t>(max_code_point) + 1u;
  const Node& node = nodes[index];
  switch (node.kind) {
    case NodeKind::character:
    case NodeKind::character_class:
    case NodeKind::any:
      return 1;
    case NodeKind::empty:
    case NodeKind::assert_begin:
    case NodeKind::assert_end:
    case NodeKind::assert_word_boundary:
    case NodeKind::assert_not_word_boundary:
      return 0;
    case NodeKind::concat: {
      std::uint64_t total = 0;
      for (const std::uint32_t child : node.children) {
        const std::uint64_t child_length = minimum_length(nodes, child);
        total = child_length >= cap - total ? cap : total + child_length;
      }
      return total;
    }
    case NodeKind::alternate: {
      std::uint64_t minimum = 0xFFFFFFFFFFFFFFFFull;
      for (const std::uint32_t child : node.children) {
        minimum = std::min(minimum, minimum_length(nodes, child));
      }
      return minimum == 0xFFFFFFFFFFFFFFFFull ? 0 : minimum;
    }
    case NodeKind::repeat: {
      const std::uint64_t child_length = minimum_length(nodes, node.children.front());
      if (child_length == 0) {
        return 0;
      }
      const std::uint64_t copies = node.min_repeat;
      return copies >= cap / child_length ? cap : copies * child_length;
    }
  }
  return 0;
}

}  // namespace

RegexCompileResult compile_regex(std::string_view pattern) {
  RegexCompileResult result;
  if (pattern.size() > max_regex_pattern_bytes) {
    result.status = RegexCompileStatus::unsupported;
    result.error_offset = max_regex_pattern_bytes;
    result.reason = "pattern exceeds the byte budget of the built-in engine";
    return result;
  }
  std::vector<Node> nodes;
  std::vector<RegexClass> classes;
  Parser parser(pattern, nodes, classes);
  std::uint32_t root = 0;
  if (!parser.parse(root)) {
    result.status = parser.unsupported() ? RegexCompileStatus::unsupported : RegexCompileStatus::invalid;
    result.error_offset = parser.error_offset();
    result.reason = parser.error_reason();
    return result;
  }
  if (parser.unsupported()) {
    result.status = RegexCompileStatus::unsupported;
    result.error_offset = parser.error_offset();
    result.reason = parser.error_reason();
    return result;
  }
  RegexProgram program;
  Emitter emitter(nodes, program);
  Fragment body;
  if (!emitter.emit(root, body)) {
    result.status = RegexCompileStatus::unsupported;
    result.error_offset = 0;
    result.reason = "pattern exceeds the compilation budget of the built-in engine";
    return result;
  }
  const std::uint32_t match = static_cast<std::uint32_t>(program.code.size());
  if (body.empty) {
    program.code.push_back(RegexInsn{RegexOp::match, 0, 0, 0});
  } else {
    // Every explicit continuation slot points at the match instruction; a fragment
    // that falls through reaches it because the match instruction is emitted next.
    emitter.patch(body, match);
    program.code.push_back(RegexInsn{RegexOp::match, 0, 0, 0});
  }
  program.classes = std::move(classes);
  const std::uint64_t length = minimum_length(nodes, root);
  program.min_length = static_cast<std::uint32_t>(std::min<std::uint64_t>(length, max_code_point));
  program.start_anchored = !program.code.empty() && program.code.front().op == RegexOp::assert_begin;
  program.valid = true;
  result.status = RegexCompileStatus::ok;
  result.program = std::move(program);
  return result;
}

}  // namespace oascpp::regex::detail
