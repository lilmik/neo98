// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The pinned Android NDK r28 libc++ does not yet implement C++20 atomic_ref.
// FEX uses it for integer storage shared with generated machine code. Keep the
// storage untouched and implement only the required operations with Clang's
// atomic builtins, preserving the requested memory ordering.
#ifdef __cplusplus
#include <atomic>
#if defined(__ANDROID__)
#include <cerrno>
#include <cstdlib>
#include <unistd.h>

// Android's libc has no valloc; POSIX allocation gives the same alignment.
inline void* valloc(size_t size) {
  void* result = nullptr;
  const int error = ::posix_memalign(&result, static_cast<size_t>(::getpagesize()), size);
  if (error != 0) {
    errno = error;
    return nullptr;
  }
  return result;
}
#endif

#if defined(__ANDROID__) && !defined(__cpp_lib_atomic_ref)
namespace std {
template <typename T>
class atomic_ref {
public:
  explicit atomic_ref(T& value) noexcept : ptr(&value) {}
  T load(memory_order order = memory_order_seq_cst) const noexcept {
    return __atomic_load_n(ptr, static_cast<int>(order));
  }
  void store(T value, memory_order order = memory_order_seq_cst) const noexcept {
    __atomic_store_n(ptr, value, static_cast<int>(order));
  }
  bool compare_exchange_strong(T& expected, T desired, memory_order success,
                               memory_order failure) const noexcept {
    return __atomic_compare_exchange_n(ptr, &expected, desired, false,
                                       static_cast<int>(success), static_cast<int>(failure));
  }
  bool compare_exchange_strong(T& expected, T desired, memory_order order = memory_order_seq_cst) const noexcept {
    const auto failure = order == memory_order_acq_rel ? memory_order_acquire :
                         order == memory_order_release ? memory_order_relaxed : order;
    return compare_exchange_strong(expected, desired, order, failure);
  }
  T fetch_add(T value, memory_order order = memory_order_seq_cst) const noexcept {
    return __atomic_fetch_add(ptr, value, static_cast<int>(order));
  }
  T fetch_sub(T value, memory_order order = memory_order_seq_cst) const noexcept {
    return __atomic_fetch_sub(ptr, value, static_cast<int>(order));
  }
  T fetch_and(T value, memory_order order = memory_order_seq_cst) const noexcept {
    return __atomic_fetch_and(ptr, value, static_cast<int>(order));
  }
  T fetch_or(T value, memory_order order = memory_order_seq_cst) const noexcept {
    return __atomic_fetch_or(ptr, value, static_cast<int>(order));
  }
private:
  T* ptr;
};
} // namespace std
#endif
#endif
