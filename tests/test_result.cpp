#include <gtest/gtest.h>

#include <memory>
#include <oascpp/binding/types.hpp>
#include <oascpp/result.hpp>
#include <string>
#include <utility>

namespace {

oascpp::Result<int> make_result(bool success) {
  if (success) {
    return 42;
  }
  return oascpp::Error{oascpp::CoreError::invalid_value, "out of range"};
}

}  // namespace

TEST(Oascpp, result_holds_a_value) {
  const oascpp::Result<int> result = make_result(true);

  EXPECT_TRUE(result.has_value());
  EXPECT_TRUE(static_cast<bool>(result));
  EXPECT_EQ(result.value(), 42);
}

TEST(Oascpp, result_holds_an_error) {
  const oascpp::Result<int> result = make_result(false);

  EXPECT_TRUE(!result.has_value());
  EXPECT_TRUE(!static_cast<bool>(result));
  EXPECT_TRUE(result.error().code == oascpp::CoreError::invalid_value);
  EXPECT_EQ(result.error().message, std::string("out of range"));
}

TEST(Oascpp, result_moves_its_value) {
  oascpp::Result<std::string> result = std::string("payload");
  const std::string taken = std::move(result).value();

  EXPECT_EQ(taken, std::string("payload"));
}

TEST(Oascpp, result_void_tracks_success) {
  const oascpp::Result<void> success;
  EXPECT_TRUE(success.has_value());
  EXPECT_TRUE(static_cast<bool>(success));

  const oascpp::Result<void> failure = oascpp::Error{oascpp::CoreError::parse_error, "bad input"};
  EXPECT_TRUE(!failure.has_value());
  EXPECT_TRUE(!static_cast<bool>(failure));
  EXPECT_TRUE(failure.error().code == oascpp::CoreError::parse_error);
}

TEST(Oascpp, result_pointer_and_deref_operators) {
  oascpp::Result<std::string> res = std::string("hello");
  static_assert(noexcept(res.value()));
  static_assert(noexcept(res.error()));
  static_assert(noexcept(res.operator->()));
  static_assert(noexcept(*res));

  EXPECT_EQ(res->size(), 5U);
  res->push_back('!');
  EXPECT_EQ(*res, std::string("hello!"));

  const oascpp::Result<std::string>& cref = res;
  static_assert(noexcept(cref.value()));
  static_assert(noexcept(cref.error()));
  static_assert(noexcept(cref.operator->()));
  static_assert(noexcept(*cref));
  EXPECT_EQ(cref->size(), 6U);
  EXPECT_EQ(*cref, std::string("hello!"));

  static_assert(noexcept(*std::move(res)));
  const std::string moved = *std::move(res);
  EXPECT_EQ(moved, std::string("hello!"));
}

TEST(Oascpp, result_value_or_and_map) {
  const oascpp::Result<int> ok = make_result(true);
  const oascpp::Result<int> err = make_result(false);

  EXPECT_EQ(ok.value_or(7), 42);
  EXPECT_EQ(err.value_or(7), 7);

  bool called = false;
  const auto mapped_ok = ok.map([&](int v) {
    called = true;
    return std::to_string(v);
  });
  EXPECT_TRUE(called);
  ASSERT_TRUE(mapped_ok.has_value());
  EXPECT_EQ(*mapped_ok, std::string("42"));

  called = false;
  const auto mapped_err = err.map([&](int v) {
    called = true;
    return std::to_string(v);
  });
  EXPECT_FALSE(called);
  ASSERT_FALSE(mapped_err.has_value());
  EXPECT_EQ(mapped_err.error().code, oascpp::CoreError::invalid_value);
  EXPECT_EQ(mapped_err.error().message, std::string("out of range"));
}

TEST(Oascpp, result_rvalue_value_or_and_map) {
  oascpp::Result<std::unique_ptr<int>> ok_ptr = std::make_unique<int>(99);
  auto extracted = std::move(ok_ptr).value_or(std::make_unique<int>(0));
  ASSERT_NE(extracted, nullptr);
  EXPECT_EQ(*extracted, 99);

  oascpp::Result<std::unique_ptr<int>> err_ptr = oascpp::Error{oascpp::CoreError::invalid_value, "missing"};
  auto fallback = std::move(err_ptr).value_or(std::make_unique<int>(12));
  ASSERT_NE(fallback, nullptr);
  EXPECT_EQ(*fallback, 12);

  oascpp::Result<std::unique_ptr<int>> ok_map = std::make_unique<int>(21);
  auto doubled = std::move(ok_map).map([](std::unique_ptr<int> p) { return *p * 2; });
  ASSERT_TRUE(doubled.has_value());
  EXPECT_EQ(*doubled, 42);

  oascpp::Result<std::unique_ptr<int>> err_map = oascpp::Error{oascpp::CoreError::parse_error, "bad"};
  bool called = false;
  auto err_mapped = std::move(err_map).map([&](std::unique_ptr<int> p) {
    called = true;
    return *p;
  });
  EXPECT_FALSE(called);
  ASSERT_FALSE(err_mapped.has_value());
  EXPECT_EQ(err_mapped.error().code, oascpp::CoreError::parse_error);
  EXPECT_EQ(err_mapped.error().message, std::string("bad"));
}

TEST(Oascpp, decode_result_ergonomics) {
  auto ok = oascpp::DecodeResult<std::string>::from_value("alpha");
  static_assert(noexcept(ok.value()));
  static_assert(noexcept(ok.diagnostics()));
  static_assert(noexcept(ok.error()));
  static_assert(noexcept(ok.operator->()));
  static_assert(noexcept(*ok));

  EXPECT_EQ(ok->size(), 5U);
  ok->append("_beta");
  EXPECT_EQ(*ok, std::string("alpha_beta"));

  const auto& cok = ok;
  static_assert(noexcept(cok.value()));
  static_assert(noexcept(cok.diagnostics()));
  static_assert(noexcept(cok.error()));
  static_assert(noexcept(cok.operator->()));
  static_assert(noexcept(*cok));
  EXPECT_EQ(cok->size(), 10U);
  EXPECT_EQ(*cok, std::string("alpha_beta"));
  EXPECT_EQ(cok.value_or("fallback"), std::string("alpha_beta"));

  const auto mapped_ok = cok.map([](const std::string& s) { return s.size(); });
  ASSERT_TRUE(mapped_ok.has_value());
  EXPECT_EQ(*mapped_ok, 10U);

  const std::string moved = *std::move(ok);
  EXPECT_EQ(moved, std::string("alpha_beta"));

  oascpp::ValidationResult diags;
  oascpp::ValidationError ve;
  ve.code = oascpp::schema::SchemaError::type_mismatch;
  ve.message = "expected string";
  oascpp::detail::ValidationResultAccess::add_error(diags, std::move(ve));
  const auto err = oascpp::DecodeResult<std::string>::from_diagnostics(std::move(diags));
  ASSERT_FALSE(err.has_value());
  EXPECT_EQ(&err.error(), &err.diagnostics());
  ASSERT_EQ(err.error().errors().size(), 1U);
  EXPECT_EQ(err.error().errors()[0].code, oascpp::schema::SchemaError::type_mismatch);
  EXPECT_EQ(err.value_or("default"), std::string("default"));

  bool called = false;
  const auto mapped_err = err.map([&](const std::string& s) {
    called = true;
    return s.size();
  });
  EXPECT_FALSE(called);
  ASSERT_FALSE(mapped_err.has_value());
  ASSERT_EQ(mapped_err.diagnostics().errors().size(), 1U);
  EXPECT_EQ(mapped_err.error().errors()[0].message, std::string("expected string"));
}

TEST(Oascpp, decode_result_rvalue_value_or_and_map) {
  auto ok_ptr = oascpp::DecodeResult<std::unique_ptr<int>>::from_value(std::make_unique<int>(5));
  auto extracted = std::move(ok_ptr).value_or(std::make_unique<int>(0));
  ASSERT_NE(extracted, nullptr);
  EXPECT_EQ(*extracted, 5);

  oascpp::ValidationResult diags;
  oascpp::ValidationError ve;
  ve.code = oascpp::CoreError::missing_field;
  ve.message = "missing";
  oascpp::detail::ValidationResultAccess::add_error(diags, std::move(ve));
  auto err_ptr = oascpp::DecodeResult<std::unique_ptr<int>>::from_diagnostics(diags);
  auto fallback = std::move(err_ptr).value_or(std::make_unique<int>(8));
  ASSERT_NE(fallback, nullptr);
  EXPECT_EQ(*fallback, 8);

  auto ok_map = oascpp::DecodeResult<std::unique_ptr<int>>::from_value(std::make_unique<int>(7));
  auto mapped = std::move(ok_map).map([](std::unique_ptr<int> p) { return *p + 1; });
  ASSERT_TRUE(mapped.has_value());
  EXPECT_EQ(*mapped, 8);

  auto err_map = oascpp::DecodeResult<std::unique_ptr<int>>::from_diagnostics(std::move(diags));
  bool called = false;
  auto mapped_err = std::move(err_map).map([&](std::unique_ptr<int> p) {
    called = true;
    return *p;
  });
  EXPECT_FALSE(called);
  ASSERT_FALSE(mapped_err.has_value());
  ASSERT_EQ(mapped_err.error().errors().size(), 1U);
  EXPECT_EQ(mapped_err.error().errors()[0].code, oascpp::CoreError::missing_field);
}
