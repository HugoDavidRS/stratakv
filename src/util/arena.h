#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

namespace stratakv {

// Asignador por bloques para la memtable: reservar es mover un puntero y todo
// se libera de golpe al destruir la arena. Solo un hilo asigna a la vez (el
// escritor), pero MemoryUsage() se puede leer desde cualquier hilo.
class Arena {
 public:
  Arena() = default;
  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;

  char* Allocate(std::size_t bytes);
  // Memoria alineada para nodos que contienen punteros atómicos.
  char* AllocateAligned(std::size_t bytes);

  [[nodiscard]] std::size_t MemoryUsage() const { return usage_.load(std::memory_order_relaxed); }

 private:
  static constexpr std::size_t kBlockSize = 4096;

  char* AllocateFallback(std::size_t bytes);
  char* AllocateNewBlock(std::size_t bytes);

  char* ptr_ = nullptr;
  std::size_t remaining_ = 0;
  std::vector<std::unique_ptr<char[]>> blocks_;
  std::atomic<std::size_t> usage_{0};
};

inline char* Arena::Allocate(std::size_t bytes) {
  if (bytes <= remaining_) {
    char* result = ptr_;
    ptr_ += bytes;
    remaining_ -= bytes;
    return result;
  }
  return AllocateFallback(bytes);
}

}  // namespace stratakv
