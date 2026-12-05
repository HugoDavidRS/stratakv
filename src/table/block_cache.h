#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "table/block.h"

namespace stratakv {

// Caché LRU de bloques descomprimidos, repartida en 16 fragmentos con su
// propio candado para que los lectores de distintos bloques no compitan.
// Los bloques se guardan como shared_ptr: si un lector todavía usa un bloque
// que se expulsa, el bloque vive hasta que el lector lo suelta.
class BlockCache {
 public:
  struct Key {
    std::uint64_t file_number;
    std::uint64_t offset;
    bool operator==(const Key&) const = default;
  };

  explicit BlockCache(std::size_t capacity_bytes);

  std::shared_ptr<const Block> Lookup(const Key& key);
  void Insert(const Key& key, std::shared_ptr<const Block> block);
  // Quita todos los bloques de un archivo (al borrarlo tras una compactación).
  void EraseFile(std::uint64_t file_number);

  [[nodiscard]] std::uint64_t hits() const { return hits_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::uint64_t misses() const { return misses_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::size_t usage() const;

 private:
  struct KeyHash {
    std::size_t operator()(const Key& k) const noexcept {
      std::uint64_t h = k.file_number * 0x9e3779b97f4a7c15ULL ^ k.offset;
      h ^= h >> 29;
      return static_cast<std::size_t>(h);
    }
  };

  struct Shard {
    using Entry = std::pair<Key, std::shared_ptr<const Block>>;
    mutable std::mutex mu;
    std::list<Entry> lru;  // el frente es el más reciente
    std::unordered_map<Key, std::list<Entry>::iterator, KeyHash> map;
    std::size_t usage = 0;
    std::size_t capacity = 0;
  };

  static constexpr std::size_t kShards = 16;
  Shard& ShardFor(const Key& key) { return shards_[KeyHash{}(key) % kShards]; }

  std::array<Shard, kShards> shards_;
  std::atomic<std::uint64_t> hits_{0};
  std::atomic<std::uint64_t> misses_{0};
};

}  // namespace stratakv
