// Example: compile an OpenAPI 3.1 document via oascpp::openapi::Document,
// resolve the registerUser request Target once, and validate + decode every
// JSON input in data/ via Target::decode<RegistrationRequest>(...).
//
// Usage: oascpp_example_user_registration <openapi.json> <data-dir>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <oascpp/adapters/nlohmann_json.hpp>
#include <oascpp/binding.hpp>
#include <oascpp/error.hpp>
#include <oascpp/openapi/openapi.hpp>
#include <oascpp/schema/formats.hpp>
#include <oascpp/schema/std_regex.hpp>
#include <oascpp/schema/validator.hpp>
#include <oascpp/value.hpp>

namespace js = oascpp::schema;
namespace oa = oascpp::openapi;
namespace jadapter = oascpp::adapters::nlohmann_json;

using oascpp::Bindings;
using oascpp::field;

namespace {

constexpr std::string_view kBaseUri = "https://example.com/registration/openapi.json";
constexpr std::string_view kOperationId = "registerUser";
constexpr std::string_view kMediaType = "application/json";

// The structs mirror the OpenAPI components. The binding layer only assigns
// fields, it never validates, so a member is std::optional exactly when the
// schema makes the property optional.
struct Address {
  std::string street;
  std::string city;
  std::string postal_code;
  std::string country;
  std::optional<std::string> region;
};

struct ContactChannel {
  std::string type;
  std::string value;
  bool verified = false;
};

struct NotificationPreferences {
  std::optional<bool> marketing;
  std::optional<bool> security;
  std::string digest;
};

struct Profile {
  std::string display_name;
  std::optional<std::string> avatar_url;
  std::vector<std::string> interests;
};

struct RegistrationRequest {
  std::string username;
  std::string email;
  std::string password;
  std::uint32_t age = 0;
  Profile profile;
  Address billing_address;
  std::optional<Address> shipping_address;
  std::vector<ContactChannel> contact_channels;
  NotificationPreferences notifications;
  std::optional<std::vector<std::string>> tags;
  std::optional<std::int64_t> id;          // readOnly, assigned by the server
  std::optional<std::string> created_at;  // readOnly, assigned by the server
};

// What the endpoint returns: the stored record with the server-assigned fields.
struct RegisteredUser {
  std::int64_t id = 0;
  std::string created_at;
  std::string status;
  RegistrationRequest request;
};

std::string read_file(const std::filesystem::path& path, std::string& error) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    error = "cannot open " + path.string();
    return {};
  }
  std::ostringstream buffer;
  buffer << stream.rdbuf();
  return buffer.str();
}

int report(std::string_view message) {
  std::cerr << "error: " << message << '\n';
  return 1;
}

bool starts_with(std::string_view text, std::string_view prefix) {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

std::string join(const std::vector<std::string>& values) {
  std::string result;
  for (const std::string& value : values) {
    if (!result.empty()) result += ", ";
    result += value;
  }
  return result;
}

std::string describe(const std::optional<std::string>& value) {
  return value.has_value() ? *value : std::string("<unset>");
}

std::string describe(const std::optional<bool>& value) {
  if (!value.has_value()) return "<unset>";
  return *value ? "true" : "false";
}

std::string describe(const Address& address) {
  std::string result = address.street + ", " + address.city + " " + address.postal_code + ", " +
                       address.country;
  if (address.region.has_value()) result += " (" + *address.region + ")";
  return result;
}

// The "server" side of the exchange: it stores the decoded request and assigns
// the readOnly fields the schema reserves for the response.
RegisteredUser store(RegistrationRequest request) {
  RegisteredUser user;
  user.id = 4021;
  user.created_at = "2026-12-11T11:00:00Z";
  bool verified = true;
  for (const ContactChannel& channel : request.contact_channels) {
    verified = verified && channel.verified;
  }
  user.status = verified ? "active" : "pending_verification";
  user.request = std::move(request);
  return user;
}

void print_user(const RegisteredUser& user) {
  const RegistrationRequest& request = user.request;
  std::cout << "     registered #" << user.id << " " << user.status << " at "
            << user.created_at << '\n';
  std::cout << "     account: " << request.username << " <" << request.email << ">, age "
            << request.age << '\n';
  std::cout << "     profile: " << request.profile.display_name << ", avatar "
            << describe(request.profile.avatar_url) << ", interests ["
            << join(request.profile.interests) << "]\n";
  std::cout << "     billing: " << describe(request.billing_address) << '\n';
  std::cout << "     shipping: "
            << (request.shipping_address.has_value() ? describe(*request.shipping_address)
                                                     : std::string("<none>"))
            << '\n';
  for (const ContactChannel& channel : request.contact_channels) {
    std::cout << "     channel: " << channel.type << "=" << channel.value
              << " verified=" << (channel.verified ? "true" : "false") << '\n';
  }
  std::cout << "     notifications: digest=" << request.notifications.digest
            << ", marketing=" << describe(request.notifications.marketing)
            << ", security=" << describe(request.notifications.security) << '\n';
  std::string tags = "<none>";
  if (request.tags.has_value()) {
    tags = request.tags->empty() ? std::string("<empty>") : join(*request.tags);
  }
  std::cout << "     tags: " << tags << '\n';
  // The password is write-only, so it is never echoed back.
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: oascpp_example_user_registration <openapi.json> <data-dir>\n";
    return 2;
  }

  const std::filesystem::path document_path = argv[1];
  const std::filesystem::path data_dir = argv[2];

  std::string error;
  const std::string document_text = read_file(document_path, error);
  if (document_text.empty()) return report(error);
  auto parsed_document = jadapter::try_parse(document_text);
  if (!parsed_document) return report("openapi document: " + parsed_document.error().message);
  oa::CompileOptions compile_options;
  compile_options.base_uri = std::string(kBaseUri);
  compile_options.validation_options.pattern_matcher = js::make_std_regex_matcher();
  compile_options.validation_options.format_checker = js::make_default_format_checker(js::is_valid_std_regex);
  compile_options.validation_options.format_assertion = true;

  auto compiled = oa::Document::compile(std::move(parsed_document.value()), std::move(compile_options));
  if (!compiled) return report("compile openapi document: " + compiled.error().message);
  const oa::Document api = std::move(compiled.value());

  auto op = api.operation(kOperationId);
  if (!op) return report("resolve operation: " + op.error().message);
  auto target = op->request_body(kMediaType);
  if (!target) return report("resolve request target: " + target.error().message);
  const oa::Target register_target = target.value();

  // Register every struct that appears as a member type; the top-level type
  // passed to Target::decode() must be registered as well.
  Bindings bindings;
  if (auto r = OASCPP_BIND(bindings, Address,
                           field("street", &Address::street),
                           field("city", &Address::city),
                           field("postalCode", &Address::postal_code),
                           field("country", &Address::country),
                           field("region", &Address::region));
      !r) {
    return report("bind Address: " + r.error().message);
  }
  if (auto r = OASCPP_BIND(bindings, ContactChannel,
                           field("kind", &ContactChannel::type),
                           field("value", &ContactChannel::value),
                           field("verified", &ContactChannel::verified));
      !r) {
    return report("bind ContactChannel: " + r.error().message);
  }
  if (auto r = OASCPP_BIND(bindings, NotificationPreferences,
                           field("marketing", &NotificationPreferences::marketing),
                           field("security", &NotificationPreferences::security),
                           field("digest", &NotificationPreferences::digest));
      !r) {
    return report("bind NotificationPreferences: " + r.error().message);
  }
  if (auto r = OASCPP_BIND(bindings, Profile,
                           field("displayName", &Profile::display_name),
                           field("avatarUrl", &Profile::avatar_url),
                           field("interests", &Profile::interests));
      !r) {
    return report("bind Profile: " + r.error().message);
  }
  if (auto r = OASCPP_BIND(bindings, RegistrationRequest,
                           field("username", &RegistrationRequest::username),
                           field("email", &RegistrationRequest::email),
                           field("password", &RegistrationRequest::password),
                           field("age", &RegistrationRequest::age),
                           field("profile", &RegistrationRequest::profile),
                           field("billingAddress", &RegistrationRequest::billing_address),
                           field("shippingAddress", &RegistrationRequest::shipping_address),
                           field("contactChannels", &RegistrationRequest::contact_channels),
                           field("notifications", &RegistrationRequest::notifications),
                           field("tags", &RegistrationRequest::tags),
                           field("id", &RegistrationRequest::id),
                           field("createdAt", &RegistrationRequest::created_at));
      !r) {
    return report("bind RegistrationRequest: " + r.error().message);
  }

  std::vector<std::filesystem::path> inputs;
  for (const std::filesystem::directory_entry& candidate :
       std::filesystem::directory_iterator(data_dir)) {
    if (candidate.is_regular_file() && candidate.path().extension() == ".json") {
      inputs.push_back(candidate.path());
    }
  }
  std::sort(inputs.begin(), inputs.end());
  if (inputs.empty()) return report("no .json inputs under " + data_dir.string());

  std::cout << "compiled " << api.schemas().entry_count() << " schema(s) from "
            << document_path.string() << ", " << inputs.size() << " input(s)\n";

  std::size_t checks = 0;
  std::size_t failures = 0;
  for (const std::filesystem::path& path : inputs) {
    const std::string name = path.stem().string();
    bool expect_valid = false;
    std::string expected;
    if (starts_with(name, "valid")) {
      expect_valid = true;
    } else if (starts_with(name, "invalid-")) {
      expected = name.substr(std::string("invalid-").size());
    } else {
      return report("unrecognised case file " + path.filename().string());
    }

    const std::string text = read_file(path, error);
    if (text.empty()) return report(error);
    auto parsed_instance = jadapter::try_parse(text);
    if (!parsed_instance) {
      return report(path.filename().string() + ": " + parsed_instance.error().message);
    }
    const oascpp::ParsedDocument instance = std::move(parsed_instance.value());

    auto decoded = register_target.decode<RegistrationRequest>(instance.root(), bindings);
    ++checks;

    if (expect_valid) {
      if (!decoded.has_value()) {
        ++failures;
        const oascpp::ValidationResult& diag = decoded.diagnostics();
        std::cout << "FAIL " << name << ": expected valid, got "
                  << (diag.first_error() != nullptr
                          ? std::string(oascpp::to_string(diag.first_error_code()))
                          : std::string("incomplete"))
                  << '\n';
        if (const oascpp::ValidationError* first = diag.first_error(); first != nullptr) {
          std::cout << "     at " << first->instance_path.to_string() << ": " << first->message
                    << '\n';
        }
        continue;
      }
      std::cout << "PASS " << name << " (valid, decoded into RegistrationRequest)\n";
      print_user(store(std::move(decoded.value())));
      continue;
    }

    const std::string actual =
        decoded.has_value()
            ? std::string("valid")
            : (decoded.diagnostics().first_error() != nullptr
                   ? std::string(oascpp::to_string(decoded.diagnostics().first_error_code()))
                   : std::string("incomplete"));
    if (actual == expected) {
      std::cout << "PASS " << name << " (" << actual << ")\n";
      continue;
    }
    ++failures;
    std::cout << "FAIL " << name << ": expected " << expected << ", got " << actual << '\n';
    if (!decoded.has_value()) {
      if (const oascpp::ValidationError* first = decoded.diagnostics().first_error(); first != nullptr) {
        std::cout << "     at " << first->instance_path.to_string() << ": " << first->message
                  << '\n';
      }
    }
  }

  std::cout << '\n' << (checks - failures) << "/" << checks << " inputs passed\n";
  return failures == 0 ? 0 : 1;
}
