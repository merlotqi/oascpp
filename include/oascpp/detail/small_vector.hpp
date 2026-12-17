/**
 * @file small_vector.hpp
 * @brief Internal fixed-capacity vector used for per-call stacks on validation and decode hot paths.
 */

#pragma once

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace oascpp::detail {

/**
 * @brief Vector that keeps up to N elements inline and moves to heap storage only when exceeded.
 * @tparam T Element type; must be default-constructible and movable.
 * @tparam N Number of elements stored inline before promotion to the heap.
 * @note No allocation occurs while size() <= N. Promotion invalidates references,
 *       pointers and iterators obtained before the move.
 */
template <class T, std::size_t N>
class SmallVector {
 public:
  SmallVector() = default;

  // Copies never touch heap_ unless the source actually spilled to the heap.
  // This matters for debug standard libraries (notably MSVC's iterator
  // debugging) that allocate bookkeeping even for an empty std::vector copy;
  // copying an inline-only SmallVector must stay allocation-free.
  SmallVector(const SmallVector& other) : size_(other.size_), on_heap_(other.on_heap_) {
    if (on_heap_) {
      heap_ = other.heap_;
    } else {
      for (std::size_t i = 0; i < size_; ++i) {
        inline_[i] = other.inline_[i];
      }
    }
  }

  SmallVector(SmallVector&& other) noexcept : size_(other.size_), on_heap_(other.on_heap_) {
    if (on_heap_) {
      heap_ = std::move(other.heap_);
    } else {
      for (std::size_t i = 0; i < size_; ++i) {
        inline_[i] = std::move(other.inline_[i]);
      }
    }
    other.size_ = 0;
    other.on_heap_ = false;
  }

  SmallVector& operator=(const SmallVector& other) {
    if (this == &other) {
      return *this;
    }
    size_ = other.size_;
    on_heap_ = other.on_heap_;
    if (on_heap_) {
      heap_ = other.heap_;
    } else {
      heap_.clear();
      for (std::size_t i = 0; i < size_; ++i) {
        inline_[i] = other.inline_[i];
      }
    }
    return *this;
  }

  SmallVector& operator=(SmallVector&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    size_ = other.size_;
    on_heap_ = other.on_heap_;
    if (on_heap_) {
      heap_ = std::move(other.heap_);
    } else {
      heap_.clear();
      for (std::size_t i = 0; i < size_; ++i) {
        inline_[i] = std::move(other.inline_[i]);
      }
    }
    other.size_ = 0;
    other.on_heap_ = false;
    return *this;
  }

  void push_back(const T& value) {
    if (!on_heap_ && size_ < N) {
      inline_[size_++] = value;
      return;
    }
    T copy = value;
    if (!on_heap_) {
      promote_to_heap();
    }
    heap_.push_back(std::move(copy));
    ++size_;
  }

  void push_back(T&& value) {
    if (!on_heap_ && size_ < N) {
      inline_[size_++] = std::move(value);
      return;
    }
    T moved = std::move(value);
    if (!on_heap_) {
      promote_to_heap();
    }
    heap_.push_back(std::move(moved));
    ++size_;
  }

  void pop_back() noexcept {
    if (size_ == 0) {
      return;
    }
    --size_;
    if (on_heap_) {
      heap_.pop_back();
    }
  }

  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }

  [[nodiscard]] T& back() noexcept { return on_heap_ ? heap_.back() : inline_[size_ - 1]; }
  [[nodiscard]] const T& back() const noexcept { return on_heap_ ? heap_.back() : inline_[size_ - 1]; }

  [[nodiscard]] T* data() noexcept { return on_heap_ ? heap_.data() : inline_.data(); }
  [[nodiscard]] const T* data() const noexcept { return on_heap_ ? heap_.data() : inline_.data(); }

  [[nodiscard]] T* begin() noexcept { return data(); }
  [[nodiscard]] T* end() noexcept { return data() + size_; }
  [[nodiscard]] const T* begin() const noexcept { return data(); }
  [[nodiscard]] const T* end() const noexcept { return data() + size_; }

  [[nodiscard]] T& operator[](std::size_t i) noexcept { return data()[i]; }
  [[nodiscard]] const T& operator[](std::size_t i) const noexcept { return data()[i]; }

 private:
  void promote_to_heap() {
    heap_.reserve(N * 2);
    for (std::size_t i = 0; i < size_; ++i) {
      heap_.push_back(std::move(inline_[i]));
    }
    on_heap_ = true;
  }

  std::array<T, N> inline_{};
  std::vector<T> heap_;
  std::size_t size_ = 0;
  bool on_heap_ = false;
};

}  // namespace oascpp::detail
