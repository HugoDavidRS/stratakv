#include "util/arena.h"

#include <cstdint>

namespace stratakv {

char* Arena::AllocateFallback(std::size_t bytes) {
  // Los objetos grandes van en su propio bloque para no desperdiciar el resto
  // del bloque actual.
  if (bytes > kBlockSize / 4) return AllocateNewBlock(bytes);
  ptr_ = AllocateNewBlock(kBlockSize);
  remaining_ = kBlockSize;
  char* result = ptr_;
  ptr_ += bytes;
  remaining_ -= bytes;
  return result;
}

char* Arena::AllocateAligned(std::size_t bytes) {
  constexpr std::size_t kAlign = alignof(std::max_align_t);
  const auto current = reinterpret_cast<std::uintptr_t>(ptr_);
  const std::size_t mod = current & (kAlign - 1);
  const std::size_t slop = mod == 0 ? 0 : kAlign - mod;
  const std::size_t needed = bytes + slop;
  if (needed <= remaining_) {
    char* result = ptr_ + slop;
    ptr_ += needed;
    remaining_ -= needed;
    return result;
  }
  // Los bloques nuevos de new[] ya vienen alineados a max_align_t.
  return AllocateFallback(bytes);
}

char* Arena::AllocateNewBlock(std::size_t bytes) {
  blocks_.push_back(std::make_unique<char[]>(bytes));
  usage_.fetch_add(bytes + sizeof(char*), std::memory_order_relaxed);
  return blocks_.back().get();
}

}  // namespace stratakv
