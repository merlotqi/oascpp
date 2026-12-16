#include "allocation_counter.hpp"

#include <cstdlib>
#include <new>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(_SANITIZE_ADDRESS_)
#define OASCPP_TEST_ALLOCATION_TRACKING 0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define OASCPP_TEST_ALLOCATION_TRACKING 0
#else
#define OASCPP_TEST_ALLOCATION_TRACKING 1
#endif
#else
#define OASCPP_TEST_ALLOCATION_TRACKING 1
#endif

namespace {

thread_local bool tracking_enabled = false;
thread_local std::size_t tracked_allocations = 0;

#if OASCPP_TEST_ALLOCATION_TRACKING
void record_allocation() noexcept {
  if (tracking_enabled) {
    ++tracked_allocations;
  }
}

void* allocate_bytes(std::size_t size) {
  record_allocation();
  void* memory = std::malloc(size == 0 ? 1 : size);
  if (memory == nullptr) {
    throw std::bad_alloc();
  }
  return memory;
}

void* allocate_bytes_nothrow(std::size_t size) noexcept {
  record_allocation();
  return std::malloc(size == 0 ? 1 : size);
}

void* allocate_aligned_bytes(std::size_t size, std::size_t alignment) {
  record_allocation();
  const std::size_t allocation_size = size == 0 ? alignment : size;
#if defined(_MSC_VER)
  void* memory = _aligned_malloc(allocation_size, alignment);
  if (memory == nullptr) {
    throw std::bad_alloc();
  }
  return memory;
#else
  void* memory = nullptr;
  if (posix_memalign(&memory, alignment, allocation_size) != 0) {
    throw std::bad_alloc();
  }
  return memory;
#endif
}

void* allocate_aligned_bytes_nothrow(std::size_t size, std::size_t alignment) noexcept {
  record_allocation();
  const std::size_t allocation_size = size == 0 ? alignment : size;
#if defined(_MSC_VER)
  return _aligned_malloc(allocation_size, alignment);
#else
  void* memory = nullptr;
  if (posix_memalign(&memory, alignment, allocation_size) != 0) {
    return nullptr;
  }
  return memory;
#endif
}

void free_bytes(void* memory) noexcept { std::free(memory); }

void free_aligned_bytes(void* memory) noexcept {
#if defined(_MSC_VER)
  _aligned_free(memory);
#else
  std::free(memory);
#endif
}

#endif

}  // namespace

namespace oascpp_test {

AllocationTrackingScope::AllocationTrackingScope() noexcept : previous_enabled_(tracking_enabled) {
  tracked_allocations = 0;
  tracking_enabled = true;
}

AllocationTrackingScope::~AllocationTrackingScope() noexcept { tracking_enabled = previous_enabled_; }

std::size_t AllocationTrackingScope::allocations() const noexcept { return tracked_allocations; }

}  // namespace oascpp_test

#if OASCPP_TEST_ALLOCATION_TRACKING
void* operator new(std::size_t size) { return allocate_bytes(size); }
void* operator new[](std::size_t size) { return allocate_bytes(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return allocate_bytes_nothrow(size); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return allocate_bytes_nothrow(size); }

void* operator new(std::size_t size, std::align_val_t alignment) {
  return allocate_aligned_bytes(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
  return allocate_aligned_bytes(size, static_cast<std::size_t>(alignment));
}
void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  return allocate_aligned_bytes_nothrow(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  return allocate_aligned_bytes_nothrow(size, static_cast<std::size_t>(alignment));
}

void operator delete(void* memory) noexcept { free_bytes(memory); }
void operator delete[](void* memory) noexcept { free_bytes(memory); }
void operator delete(void* memory, std::size_t) noexcept { free_bytes(memory); }
void operator delete[](void* memory, std::size_t) noexcept { free_bytes(memory); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { free_bytes(memory); }
void operator delete[](void* memory, const std::nothrow_t&) noexcept { free_bytes(memory); }
void operator delete(void* memory, std::align_val_t) noexcept { free_aligned_bytes(memory); }
void operator delete[](void* memory, std::align_val_t) noexcept { free_aligned_bytes(memory); }
void operator delete(void* memory, std::size_t, std::align_val_t) noexcept { free_aligned_bytes(memory); }
void operator delete[](void* memory, std::size_t, std::align_val_t) noexcept { free_aligned_bytes(memory); }
void operator delete(void* memory, std::align_val_t, const std::nothrow_t&) noexcept { free_aligned_bytes(memory); }
void operator delete[](void* memory, std::align_val_t, const std::nothrow_t&) noexcept { free_aligned_bytes(memory); }
#endif

#undef OASCPP_TEST_ALLOCATION_TRACKING
