r"""Generate include/oascpp/schema/detail/unicode_properties.hpp.

The engine needs General_Category data for the \p{...} escapes. Rather than
approximating the categories the way a byte-oriented translation does, the tables are
generated from the Unicode database that ships with Python and committed, so the build
needs no code-generation step and the version is pinned inside the file.

Run with a Python build carrying Unicode 16.0.0:  python tools/unicode_properties.py
"""

from __future__ import annotations

import pathlib
import sys
import unicodedata

MAX_CODE_POINT = 0x110000
REQUIRED_UNICODE_VERSION = "16.0.0"
DEFAULT_OUTPUT = pathlib.Path(__file__).resolve().parent.parent / "include/oascpp/schema/detail/unicode_properties.hpp"
# An explicit destination keeps the committed header and the generated one identical;
# it exists so the file can be produced somewhere writable and then moved into place.
OUTPUT = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_OUTPUT

# Cn (unassigned) and Cs (surrogates) are absent on purpose: an unassigned code point
# has no category to match, and a surrogate can never come out of the UTF-8 decoder.
SINGLETONS = [
    "Cc",
    "Lu", "Ll", "Lt", "Lm", "Lo",
    "Mn", "Mc", "Me",
    "Nd", "Nl", "No",
    "Pc", "Pd", "Ps", "Pe", "Pi", "Pf", "Po",
    "Sm", "Sc", "Sk", "So",
    "Zs", "Zl", "Zp",
]

AGGREGATES = {
    "L": ["Lu", "Ll", "Lt", "Lm", "Lo"],
    "M": ["Mn", "Mc", "Me"],
    "N": ["Nd", "Nl", "No"],
    "P": ["Pc", "Pd", "Ps", "Pe", "Pi", "Pf", "Po"],
    "S": ["Sm", "Sc", "Sk", "So"],
    "Z": ["Zs", "Zl", "Zp"],
}

ALIASES = {
    "Cc": ["Cc", "Control"],
    "L": ["L", "Letter"],
    "Lu": ["Lu", "Uppercase_Letter"],
    "Ll": ["Ll", "Lowercase_Letter"],
    "Lt": ["Lt", "Titlecase_Letter"],
    "Lm": ["Lm", "Modifier_Letter"],
    "Lo": ["Lo", "Other_Letter"],
    "M": ["M", "Mark", "Combining_Mark"],
    "Mn": ["Mn", "Nonspacing_Mark"],
    "Mc": ["Mc", "Spacing_Mark"],
    "Me": ["Me", "Enclosing_Mark"],
    "N": ["N", "Number"],
    "Nd": ["Nd", "Decimal_Number", "Digit", "digit"],
    "Nl": ["Nl", "Letter_Number"],
    "No": ["No", "Other_Number"],
    "P": ["P", "Punctuation", "punct"],
    "Pc": ["Pc", "Connector_Punctuation"],
    "Pd": ["Pd", "Dash_Punctuation"],
    "Ps": ["Ps", "Open_Punctuation"],
    "Pe": ["Pe", "Close_Punctuation"],
    "Pi": ["Pi", "Initial_Punctuation"],
    "Pf": ["Pf", "Final_Punctuation"],
    "Po": ["Po", "Other_Punctuation"],
    "S": ["S", "Symbol"],
    "Sm": ["Sm", "Math_Symbol"],
    "Sc": ["Sc", "Currency_Symbol"],
    "Sk": ["Sk", "Modifier_Symbol"],
    "So": ["So", "Other_Symbol"],
    "Z": ["Z", "Separator"],
    "Zs": ["Zs", "Space_Separator"],
    "Zl": ["Zl", "Line_Separator"],
    "Zp": ["Zp", "Paragraph_Separator"],
    "ASCII": ["ASCII"],
    "Alphabetic": ["Alphabetic"],
}


def scan_categories() -> dict[str, list[tuple[int, int]]]:
    """One pass over the whole code space, collecting an interval list per category."""
    by_category: dict[str, list[tuple[int, int]]] = {}
    previous = unicodedata.category(chr(0))
    start = 0
    for code_point in range(1, MAX_CODE_POINT):
        category = unicodedata.category(chr(code_point))
        if category != previous:
            by_category.setdefault(previous, []).append((start, code_point - 1))
            previous = category
            start = code_point
    by_category.setdefault(previous, []).append((start, MAX_CODE_POINT - 1))
    return by_category


def merge(ranges: list[tuple[int, int]]) -> list[tuple[int, int]]:
    merged: list[tuple[int, int]] = []
    for first, last in sorted(ranges):
        if merged and first <= merged[-1][1] + 1:
            merged[-1] = (merged[-1][0], max(merged[-1][1], last))
        else:
            merged.append((first, last))
    return merged


def main() -> int:
    if unicodedata.unidata_version != REQUIRED_UNICODE_VERSION:
        print(
            f"requires Unicode {REQUIRED_UNICODE_VERSION}, but this Python provides "
            f"{unicodedata.unidata_version}",
            file=sys.stderr,
        )
        return 1
    by_category = scan_categories()
    tables: dict[str, list[tuple[int, int]]] = {}
    for name, members in AGGREGATES.items():
        collected: list[tuple[int, int]] = []
        for member in members:
            collected.extend(by_category.get(member, []))
        tables[name] = merge(collected)
    for name in SINGLETONS:
        tables[name] = merge(by_category.get(name, []))
    # The two binary properties the engine advertises. ASCII is exact; Alphabetic is the
    # general category part of the derived property, because Other_Alphabetic lives in
    # DerivedCoreProperties and Python's database does not expose it.
    tables["ASCII"] = [(0, 0x7F)]
    tables["Alphabetic"] = merge(tables["L"] + tables["Nl"])

    entries: list[tuple[str, str]] = []
    for name, aliases in ALIASES.items():
        entries.extend((alias, name) for alias in aliases)
    entries.sort()

    out: list[str] = [
        "/**",
        " * @file unicode_properties.hpp",
        " * @brief Code-point interval tables for the \\p{...} escapes.",
        " *",
        " * Generated by tools/unicode_properties.py from the Unicode " + unicodedata.unidata_version + " database.",
        " * Do not edit by hand: regenerate and commit the result so the tables stay in",
        " * lock step with the version recorded below.",
        " *",
        " * General_Category is covered, plus the binary properties ASCII (exact) and",
        " * Alphabetic (approximated as L + Nl). Script properties and every other binary",
        " * property are reported as unsupported instead of guessed.",
        " */",
        "",
        "#pragma once",
        "",
        "#include <cstddef>",
        "#include <oascpp/schema/detail/regex_program.hpp>",
        "#include <string_view>",
        "",
        "namespace oascpp::schema::detail::unicode {",
        "",
        "/** @brief Unicode version the tables below were generated from. */",
        'inline constexpr std::string_view version = "' + unicodedata.unidata_version + '";',
        "",
        "/** @brief One named set of code-point intervals. */",
        "struct PropertyTable {",
        "  const RegexRange* ranges = nullptr;",
        "  std::size_t size = 0;",
        "};",
        "",
        "// clang-format off",
        "",
    ]
    for name in sorted(tables):
        ranges = tables[name]
        label = {"ASCII": "ASCII (U+0000..U+007F)", "Alphabetic": "Alphabetic (L + Nl)"}.get(name, "General_Category " + name)
        out.append("/** @brief " + label + " (" + str(len(ranges)) + " intervals). */")
        out.append("inline constexpr RegexRange k" + name + "[] = {")
        out.extend("    {0x%X, 0x%X}," % (first, last) for first, last in ranges)
        out.extend(["};", ""])
    out.extend([
        "namespace detail_ {",
        "",
        "struct Entry {",
        "  std::string_view name;",
        "  PropertyTable table;",
        "};",
        "",
        "// Sorted by name so lookup is a binary search.",
        "inline constexpr Entry kEntries[] = {",
    ])
    for alias, name in entries:
        out.append('    {"' + alias + '", {k' + name + ', sizeof(k' + name + ') / sizeof(RegexRange)}},')
    out.extend([
        "};",
        "",
        "// clang-format on",
        "",
        "}  // namespace detail_",
        "",
        "/**",
        " * @brief Finds the table for a property name, or nullptr when it is not covered.",
        " *",
        " * Names are the General_Category short and long forms (L, Letter, Lu, Nd, ...).",
        " */",
        "[[nodiscard]] inline const PropertyTable* find_property(std::string_view name) noexcept {",
        "  std::size_t low = 0;",
        "  std::size_t high = sizeof(detail_::kEntries) / sizeof(detail_::kEntries[0]);",
        "  while (low < high) {",
        "    const std::size_t middle = low + (high - low) / 2;",
        "    const detail_::Entry& entry = detail_::kEntries[middle];",
        "    if (entry.name == name) {",
        "      return &entry.table;",
        "    }",
        "    if (entry.name < name) {",
        "      low = middle + 1;",
        "    } else {",
        "      high = middle;",
        "    }",
        "  }",
        "  return nullptr;",
        "}",
        "",
        "}  // namespace oascpp::schema::detail::unicode",
    ])

    OUTPUT.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    total = sum(len(ranges) for ranges in tables.values())
    print("wrote", OUTPUT.name, "tables", len(tables), "intervals", total, "bytes", OUTPUT.stat().st_size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
