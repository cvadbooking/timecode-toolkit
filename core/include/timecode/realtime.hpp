#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace timecode {

// A bounded single-producer/single-consumer queue. One slot is reserved so
// full and empty states remain distinguishable without locks.
template <typename T, std::size_t Capacity>
class SpscQueue {
  static_assert(Capacity >= 2);
  static_assert(std::is_trivially_copyable_v<T>);

 public:
  [[nodiscard]] bool push(const T& value) noexcept {
    const auto write = write_.load(std::memory_order_relaxed);
    const auto next = increment(write);
    if (next == read_.load(std::memory_order_acquire)) {
      return false;
    }
    values_[write] = value;
    write_.store(next, std::memory_order_release);
    return true;
  }

  [[nodiscard]] bool pop(T& value) noexcept {
    const auto read = read_.load(std::memory_order_relaxed);
    if (read == write_.load(std::memory_order_acquire)) {
      return false;
    }
    value = values_[read];
    read_.store(increment(read), std::memory_order_release);
    return true;
  }

  void clear() noexcept {
    const auto write = write_.load(std::memory_order_acquire);
    read_.store(write, std::memory_order_release);
  }

  [[nodiscard]] bool empty() const noexcept {
    return read_.load(std::memory_order_acquire) ==
           write_.load(std::memory_order_acquire);
  }

  static constexpr std::size_t usableCapacity() noexcept {
    return Capacity - 1;
  }

 private:
  [[nodiscard]] static constexpr std::size_t increment(
      std::size_t value) noexcept {
    return (value + 1) % Capacity;
  }

  alignas(64) std::array<T, Capacity> values_{};
  alignas(64) std::atomic<std::size_t> read_{0};
  alignas(64) std::atomic<std::size_t> write_{0};
};

}  // namespace timecode
