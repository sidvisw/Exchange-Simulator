#pragma once

#include <cstdint>
#include <vector>
#include <cstdlib>
#include "macros.h"

namespace Common {

// High-performance memory pool 
template<typename T>
class MemPool final {
public:
  explicit MemPool(std::size_t num_elements, std::size_t grow_size = 0)
    : grow_size_(grow_size ? grow_size : num_elements),
      capacity_(0) {
    allocateBlock(num_elements);
  }

  ~MemPool() {
    for (void* buf : buffers_) {
      std::free(buf);
    }
  }

  MemPool() = delete;
  MemPool(const MemPool&) = delete;
  MemPool(MemPool&&) = delete;
  MemPool& operator=(const MemPool&) = delete;
  MemPool& operator=(MemPool&&) = delete;

  // Allocate an object from the pool
  template<typename... Args>
  inline auto allocate(Args&&... args) noexcept -> T* {
    if (free_ptrs_.empty()) [[unlikely]] {
      allocateBlock(grow_size_);
    }
    
    T* ptr = free_ptrs_.back();
    free_ptrs_.pop_back();
    
    // Placement new for in-place construction
    new (ptr) T(std::forward<Args>(args)...);
    
    return ptr;
  }

  // Deallocate an object back to the pool
  inline auto deallocate(T* ptr) noexcept -> void {
    if (ptr == nullptr) return;
    
    // Call destructor
    ptr->~T();
    
    // Return pointer to free list
    free_ptrs_.push_back(ptr);
  }

  // Get number of allocated objects
  inline auto allocated() const noexcept -> std::size_t {
    return capacity_ - free_ptrs_.size();
  }

  // Get pool capacity
  inline auto capacity() const noexcept -> std::size_t {
    return capacity_;
  }

private:
  std::size_t grow_size_;
  std::size_t capacity_;
  std::vector<void*> buffers_;      // Pointers to allocated blocks
  std::vector<T*> free_ptrs_;       // Free object pointers

  void allocateBlock(std::size_t block_size) {
    void* buf = std::malloc(sizeof(T) * block_size);
    ASSERT(buf != nullptr, "Memory allocation failed");
    
    buffers_.push_back(buf);
    
    T* block_start = reinterpret_cast<T*>(buf);
    free_ptrs_.reserve(free_ptrs_.size() + block_size);
    for (std::size_t i = 0; i < block_size; ++i) {
      free_ptrs_.push_back(&block_start[i]);
    }
    
    capacity_ += block_size;
  }
};

}
