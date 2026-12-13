/**
 * @file fuzz_json_pointer.cpp
 * @brief libFuzzer harness for RFC 6901 reference-token escaping.
 *
 * Escaping and unescaping are used while rendering diagnostics, so they run on
 * strings that came from a malformed document. Two properties are asserted, not
 * merely exercised:
 *   - escape() then unescape() reproduces the input byte for byte, including
 *     inputs that already contain "~0" or "~1" sequences;
 *   - unescape() is total: lone '~', "~2" and truncated escapes pass through.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <oascpp/json_pointer.hpp>
#include <string>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string_view token(reinterpret_cast<const char*>(data), size);

  const std::string escaped = oascpp::escape_pointer_token(token);
  std::string appended;
  oascpp::append_escaped_pointer_token(appended, token);
  if (appended != escaped) {
    std::abort();
  }

  // A literal "~" must survive as "~0", never collapse into an escape pair.
  if (oascpp::unescape_pointer_token(escaped) != token) {
    std::abort();
  }

  // Arbitrary input may contain a lone '~' or an unknown escape; unescaping it
  // must not crash and must stay within the input length.
  const std::string unescaped = oascpp::unescape_pointer_token(token);
  if (unescaped.size() > token.size()) {
    std::abort();
  }
  return 0;
}
