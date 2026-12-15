#pragma once

#include <cstddef>

namespace oascpp_test {

#if defined(__SANITIZE_ADDRESS__) || defined(_SANITIZE_ADDRESS_)
inline constexpr bool allocation_tracking_available = false;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
inline constexpr bool allocation_tracking_available = false;
#else
inline constexpr bool allocation_tracking_available = true;
#endif
#else
inline constexpr bool allocation_tracking_available = true;
#endif

/** @brief Counts global allocations made while the scope is alive. */
class AllocationTrackingScope {
 public:
  AllocationTrackingScope() noexcept;
  ~AllocationTrackingScope() noexcept;

  AllocationTrackingScope(const AllocationTrackingScope&) = delete;
  AllocationTrackingScope& operator=(const AllocationTrackingScope&) = delete;

  [[nodiscard]] std::size_t allocations() const noexcept;

 private:
  bool previous_enabled_;
};

}  // namespace oascpp_test
