/**
 * @file fuzz_regex.cpp
 * @brief libFuzzer harness for the ECMA-262 compiler and matcher.
 *
 * The first NUL byte separates the pattern from the candidate. Inputs without a
 * separator use the whole input as the pattern and an empty candidate. The
 * harness exercises compilation, tri-state matching, fallback delegation, and
 * the list of unsupported patterns.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <oascpp/regex/ecma_262.hpp>
#include <string>
#include <string_view>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const std::size_t separator = input.find('\0');
  const std::string_view pattern = separator == std::string_view::npos ? input : input.substr(0, separator);
  const std::string_view candidate =
      separator == std::string_view::npos ? std::string_view() : input.substr(separator + 1);

  const std::vector<std::string_view> patterns{pattern};
  const oascpp::regex::CompiledEcma262Table table(patterns);
  const oascpp::regex::MatchResult result = table.match_result(pattern, candidate);
  static_cast<void>(oascpp::regex::is_valid_ecma_262(pattern));
  static_cast<void>(table.unsupported_patterns());

  const oascpp::regex::Matcher fallback = [](std::string_view source, std::string_view text) { return source == text; };
  const oascpp::regex::MatchResult with_fallback = table.match_result_with(pattern, candidate, fallback);
  if (result == oascpp::regex::MatchResult::matched && with_fallback == oascpp::regex::MatchResult::unavailable) {
    std::abort();
  }
  return 0;
}
