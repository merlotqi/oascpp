/**
 * @file uri.cpp
 * @brief RFC 3986 reference resolution, reduced to what $ref actually needs.
 *
 * parse_uri() splits a reference into the five components plus presence flags;
 * resolve_uri() is section 5.2.2 (transformations) on top of 5.2.4
 * (remove_dot_segments); percent_decode() is applied to fragments only, never to
 * a whole reference, because decoding a path before splitting it would turn an
 * encoded '/' into a separator.
 *
 * canonical_uri() is a registry-key helper: it strips the fragment, folds the
 * scheme and host to ASCII lower case, and removes the default port for HTTP and
 * HTTPS. It does not perform broader RFC syntax or path normalisation.
 */

#include "uri.hpp"

#include <cstddef>
#include <utility>

namespace oascpp::detail {
namespace {

[[nodiscard]] bool is_alpha(char character) noexcept {
  return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

[[nodiscard]] char tolower_ascii(char character) noexcept {
  return (character >= 'A' && character <= 'Z') ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] bool is_scheme_char(char character) noexcept {
  return is_alpha(character) || (character >= '0' && character <= '9') || character == '+' || character == '-' ||
         character == '.';
}

[[nodiscard]] int hex_value(char character) noexcept {
  if (character >= '0' && character <= '9') {
    return character - '0';
  }
  if (character >= 'a' && character <= 'f') {
    return character - 'a' + 10;
  }
  if (character >= 'A' && character <= 'F') {
    return character - 'A' + 10;
  }
  return -1;
}

// Drops everything after the last '/' of `output`, as required by the "/../"
// branch of RFC 3986 section 5.2.4.
void remove_last_segment(std::string& output) {
  const std::size_t slash = output.rfind('/');
  if (slash == std::string::npos) {
    output.clear();
  } else {
    output.resize(slash);
  }
}

[[nodiscard]] std::string recompose(const ParsedUri& uri) {
  std::string out;
  if (!uri.scheme.empty()) {
    out += uri.scheme;
    out.push_back(':');
  }
  if (uri.has_authority) {
    out += "//";
    out += uri.authority;
  }
  out += uri.path;
  if (uri.has_query) {
    out.push_back('?');
    out += uri.query;
  }
  if (uri.has_fragment) {
    out.push_back('#');
    out += uri.fragment;
  }
  return out;
}

// RFC 3986 section 5.2.3.
[[nodiscard]] std::string merge_paths(const ParsedUri& base, std::string_view reference_path) {
  if (base.has_authority && base.path.empty()) {
    std::string merged = "/";
    merged.append(reference_path);
    return merged;
  }
  const std::size_t slash = base.path.rfind('/');
  if (slash == std::string::npos) {
    return std::string(reference_path);
  }
  std::string merged = base.path.substr(0, slash + 1);
  merged.append(reference_path);
  return merged;
}

}  // namespace

ParsedUri parse_uri(std::string_view input) {
  ParsedUri uri;
  std::string_view rest = input;

  const std::size_t hash = rest.find('#');
  if (hash != std::string_view::npos) {
    uri.has_fragment = true;
    uri.fragment = std::string(rest.substr(hash + 1));
    rest = rest.substr(0, hash);
  }

  const std::size_t question = rest.find('?');
  if (question != std::string_view::npos) {
    uri.has_query = true;
    uri.query = std::string(rest.substr(question + 1));
    rest = rest.substr(0, question);
  }

  // A scheme is only recognised at the very start and only when it has the
  // RFC 3986 shape; a ':' inside a path must not be mistaken for one.
  const std::size_t colon = rest.find(':');
  if (colon != std::string_view::npos && colon > 0) {
    bool valid = is_alpha(rest[0]);
    for (std::size_t index = 1; index < colon && valid; ++index) {
      valid = is_scheme_char(rest[index]);
    }
    if (valid) {
      uri.scheme = std::string(rest.substr(0, colon));
      rest = rest.substr(colon + 1);
    }
  }

  // Keep the flag separate from authority.empty(): "//" has an authority that
  // is present but empty, which matters when recomposing and resolving refs.
  if (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/') {
    uri.has_authority = true;
    const std::string_view after = rest.substr(2);
    const std::size_t slash = after.find('/');
    if (slash == std::string_view::npos) {
      uri.authority = std::string(after);
      rest = std::string_view();
    } else {
      uri.authority = std::string(after.substr(0, slash));
      rest = after.substr(slash);
    }
  }

  uri.path = std::string(rest);
  return uri;
}

std::string remove_dot_segments(std::string_view path) {
  // RFC 3986 section 5.2.4, applied verbatim: each branch rewrites the input
  // prefix and only the final branch copies a segment into the output.
  std::string input(path);
  std::string output;
  while (!input.empty()) {
    if (input.compare(0, 3, "../") == 0) {
      input.erase(0, 3);
    } else if (input.compare(0, 2, "./") == 0) {
      input.erase(0, 2);
    } else if (input.compare(0, 3, "/./") == 0) {
      input.replace(0, 3, "/");
    } else if (input == "/.") {
      input = "/";
    } else if (input.compare(0, 4, "/../") == 0) {
      input.replace(0, 4, "/");
      remove_last_segment(output);
    } else if (input == "/..") {
      input = "/";
      remove_last_segment(output);
    } else if (input == "." || input == "..") {
      input.clear();
    } else {
      const std::size_t from = input.front() == '/' ? 1 : 0;
      std::size_t next = input.find('/', from);
      if (next == std::string::npos) {
        next = input.size();
      }
      output.append(input, 0, next);
      input.erase(0, next);
    }
  }
  return output;
}

std::string resolve_uri(std::string_view base, std::string_view reference) {
  const ParsedUri base_uri = parse_uri(base);
  const ParsedUri ref = parse_uri(reference);

  ParsedUri target;
  if (!ref.scheme.empty()) {
    target.scheme = ref.scheme;
    target.has_authority = ref.has_authority;
    target.authority = ref.authority;
    target.path = remove_dot_segments(ref.path);
    target.has_query = ref.has_query;
    target.query = ref.query;
  } else {
    if (ref.has_authority) {
      target.has_authority = true;
      target.authority = ref.authority;
      target.path = remove_dot_segments(ref.path);
      target.has_query = ref.has_query;
      target.query = ref.query;
    } else {
      if (ref.path.empty()) {
        // An empty reference path inherits the base query as well as its path;
        // only an explicit '?' replaces the query.
        target.path = base_uri.path;
        if (ref.has_query) {
          target.has_query = true;
          target.query = ref.query;
        } else {
          target.has_query = base_uri.has_query;
          target.query = base_uri.query;
        }
      } else {
        if (ref.path.front() == '/') {
          target.path = remove_dot_segments(ref.path);
        } else {
          target.path = remove_dot_segments(merge_paths(base_uri, ref.path));
        }
        target.has_query = ref.has_query;
        target.query = ref.query;
      }
      target.has_authority = base_uri.has_authority;
      target.authority = base_uri.authority;
    }
    target.scheme = base_uri.scheme;
  }

  // The fragment always comes from the reference, even when it supplies no
  // other URI component; an empty reference therefore keeps only the base URI.
  target.has_fragment = ref.has_fragment;
  target.fragment = ref.fragment;
  return recompose(target);
}

std::string canonical_uri(std::string_view uri) {
  ParsedUri parsed = parse_uri(uri);
  parsed.has_fragment = false;
  parsed.fragment.clear();

  for (char& character : parsed.scheme) {
    character = tolower_ascii(character);
  }
  if (parsed.has_authority) {
    std::string_view authority = parsed.authority;
    std::string userinfo;
    const std::size_t at = authority.rfind('@');
    if (at != std::string_view::npos) {
      userinfo.assign(authority.substr(0, at + 1));
      authority.remove_prefix(at + 1);
    }

    std::string host;
    std::string port;
    bool has_port = false;
    if (!authority.empty() && authority.front() == '[') {
      const std::size_t close = authority.find(']');
      if (close != std::string_view::npos) {
        host.assign(authority.substr(0, close + 1));
        const std::string_view tail = authority.substr(close + 1);
        if (!tail.empty() && tail.front() == ':') {
          has_port = true;
          port.assign(tail.substr(1));
        }
      } else {
        host.assign(authority);
      }
    } else {
      const std::size_t colon = authority.rfind(':');
      if (colon == std::string_view::npos) {
        host.assign(authority);
      } else {
        host.assign(authority.substr(0, colon));
        has_port = true;
        port.assign(authority.substr(colon + 1));
      }
    }
    for (char& character : host) {
      character = tolower_ascii(character);
    }
    const bool default_port = (parsed.scheme == "http" && port == "80") || (parsed.scheme == "https" && port == "443");
    parsed.authority = std::move(userinfo);
    parsed.authority += host;
    if (has_port && !default_port) {
      parsed.authority.push_back(':');
      parsed.authority += port;
    }
  }
  // Dot segments are removed so a base URI and the same-document reference it
  // resolves against compare equal (resolve_uri already removes them).
  parsed.path = remove_dot_segments(parsed.path);
  return recompose(parsed);
}

std::string_view uri_fragment(std::string_view uri) noexcept {
  const std::size_t hash = uri.find('#');
  return hash == std::string_view::npos ? std::string_view() : uri.substr(hash + 1);
}

bool has_uri_fragment(std::string_view uri) noexcept { return uri.find('#') != std::string_view::npos; }

std::string percent_decode(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  for (std::size_t index = 0; index < input.size(); ++index) {
    // Invalid or truncated escapes are preserved verbatim; reference
    // resolution must not fail because of a malformed percent sequence.
    if (input[index] == '%' && index + 2 < input.size()) {
      const int high = hex_value(input[index + 1]);
      const int low = hex_value(input[index + 2]);
      if (high >= 0 && low >= 0) {
        out.push_back(static_cast<char>((high << 4) | low));
        index += 2;
        continue;
      }
    }
    out.push_back(input[index]);
  }
  return out;
}

}  // namespace oascpp::detail
